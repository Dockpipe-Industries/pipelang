// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const childProcess = require("child_process");
const path = require("path");
const { MessageReader, FrameTooLargeError, OutputQueueFullError, MAX_FRAME_BYTES, writeMessage } = require("./protocol");

class LanguageClient {
  constructor(settings, onNotification, onError, spawn = childProcess.spawn) {
    this.nextId = 0;
    this.pending = new Map();
    this.disposed = false;
    this.onError = onError;
    this.process = spawn(process.execPath, [path.join(__dirname, "language-server.js"), "--stdio"], {
      env: { ...process.env, ELECTRON_RUN_AS_NODE: "1" }, windowsHide: true, shell: false,
      stdio: ["pipe", "pipe", "pipe"]
    });
    const reader = new MessageReader((message) => {
      if (this.disposed) {
        if (this.shutdownId !== undefined && message.id === this.shutdownId) {
          this.shutdownId = undefined;
          if (message.result !== null || message.error)
            this.process.kill();
          else
            writeMessage(this.process.stdin, { jsonrpc: "2.0", method: "exit" });
        }
        return;
      }

      if (message.id !== undefined) {
        const request = this.pending.get(message.id);
        if (!request)
          return;

        this.pending.delete(message.id);
        clearTimeout(request.timer);
        request.cancellation?.dispose();
        if (message.error)
          request.reject(Object.assign(new Error(message.error.message), { code: message.error.code }));
        else request.resolve(message.result);
      } else {
        onNotification(message.method, message.params);
      }
    }, (error) => this.fail(error));
    this.process.stdout.on("data", (data) => reader.push(data));
    this.process.stderr.on("data", (data) => onError(new Error(data.toString("utf8").slice(0, 8192))));
    this.process.on("error", (error) => this.fail(error));
    this.closed = new Promise((resolve) => {
      this.process.once("close", (code, signal) => {
        clearTimeout(this.shutdownTimer);
        resolve({ code, signal });
      });
    });
    this.process.on("exit", () => {
      if (!this.disposed)
        this.fail(new Error("PipeLang language server exited"));
    });
    this.process.stdin.on("error", (error) => this.fail(error));
    this.ready = this.request("initialize", { processId: process.pid, capabilities: {}, initializationOptions: settings }).then((result) => {
      if (!result?.capabilities)
        throw new Error("PipeLang language server did not acknowledge initialization");

      this.notify("initialized", {});
      this.initialized = true;
    });
  }

  notify(method, params) {
    if (this.disposed)
      return false;

    try {
      writeMessage(this.process.stdin, { jsonrpc: "2.0", method, params });
      return true;
    } catch (error) {
      if (!(error instanceof FrameTooLargeError || error instanceof OutputQueueFullError))
        this.fail(error);
      return false;
    }
  }

  get writeBackpressured() {
    return this.process.stdin.writableLength > MAX_FRAME_BYTES * 2;
  }

  async waitForWritable() {
    const stream = this.process.stdin;
    if (this.disposed || stream.destroyed || !stream.writableNeedDrain)
      return;

    await new Promise((resolve) => {
      const finish = () => {
        stream.removeListener("drain", finish);
        stream.removeListener("close", finish);
        resolve();
      };
      stream.once("drain", finish);
      stream.once("close", finish);
    });
  }

  request(method, params, token) {
    if (this.disposed || token?.isCancellationRequested)
      return Promise.resolve(null);
    if (this.pending.size >= 64)
      return Promise.reject(new Error("PipeLang client pending request limit exceeded"));

    const id = ++this.nextId;
    return new Promise((resolve, reject) => {
      const finish = () => {
        const request = this.pending.get(id);
        if (!request)
          return;

        this.pending.delete(id);
        clearTimeout(request.timer);
        request.cancellation?.dispose();
        this.notify("$/cancelRequest", { id });
        resolve(null);
      };
      const timer = setTimeout(finish, 65000);
      const cancellation = token?.onCancellationRequested(finish);
      this.pending.set(id, { resolve, reject, timer, cancellation });
      try {
        writeMessage(this.process.stdin, { jsonrpc: "2.0", id, method, params });
      } catch (error) {
        this.pending.delete(id);
        clearTimeout(timer);
        cancellation?.dispose();
        reject(error);
      }
    });
  }

  fail(error) {
    if (this.disposed)
      return;

    this.dispose(false);
    this.onError(error, true);
  }

  dispose(graceful = true) {
    if (this.disposed)
      return this.closed;

    this.disposed = true;
    for (const request of this.pending.values()) {
      clearTimeout(request.timer);
      request.cancellation?.dispose();
      request.resolve(null);
    }
    this.pending.clear();
    if (!graceful || !this.initialized) {
      this.process.kill();
      return this.closed;
    }

    this.shutdownId = ++this.nextId;
    this.shutdownTimer = setTimeout(() => this.process.kill("SIGKILL"), 1500);
    try {
      writeMessage(this.process.stdin, { jsonrpc: "2.0", id: this.shutdownId, method: "shutdown" });
    } catch {
      this.process.kill();
    }
    return this.closed;
  }
}

module.exports = { LanguageClient };
