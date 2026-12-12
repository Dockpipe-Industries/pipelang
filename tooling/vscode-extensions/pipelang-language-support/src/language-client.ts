// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type { CancellationToken, Disposable } from "vscode";
import type { Settings } from "./analysis";
import type { Notification, Results, RequestId } from "./messages";
import childProcess = require("child_process");
import path = require("path");
import { MessageReader, FrameTooLargeError, OutputQueueFullError, MAX_FRAME_BYTES, writeMessage } from "./protocol";

interface Pending {
  resolve(value: unknown): void;
  reject(error: Error): void;
  timer: NodeJS.Timeout;
  cancellation?: Disposable;
}

export interface Exit {
  code: number | null;
  signal: NodeJS.Signals | null;
}

/** Own one stdio server and its bounded set of cancellable requests. */
class LanguageClient {
  private nextId: number;
  readonly pending: Map<RequestId, Pending>;
  private disposed: boolean;
  private initialized = false;
  private shutdownId?: number;
  private shutdownTimer?: NodeJS.Timeout;
  private readonly process: childProcess.ChildProcessWithoutNullStreams;
  readonly closed: Promise<Exit>;
  readonly ready: Promise<void>;

  constructor(settings: Partial<Settings>,
    onNotification: (...notification: Notification) => void,
    private readonly onError: (error: Error, terminal?: boolean) => void,
    spawn: (command: string, args: string[], options: childProcess.SpawnOptionsWithoutStdio) =>
      childProcess.ChildProcessWithoutNullStreams = childProcess.spawn) {
    this.nextId = 0;
    this.pending = new Map();
    this.disposed = false;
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
        onNotification(...[message.method, message.params] as Notification);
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

  /** Return false when the notification could not be queued. */
  notify(method: string, params: object) {
    if (this.disposed)
      return false;

    try {
      writeMessage(this.process.stdin, { jsonrpc: "2.0", method, params });
      return true;
    } catch (error) {
      if (!(error instanceof FrameTooLargeError || error instanceof OutputQueueFullError))
        this.fail(error instanceof Error ? error : new Error(String(error)));
      return false;
    }
  }

  get writeBackpressured() {
    return this.process.stdin.writableLength > MAX_FRAME_BYTES * 2;
  }

  /** Wait for pending writes to drain or the server pipe to close. */
  async waitForWritable() {
    const stream = this.process.stdin;
    if (this.disposed || stream.destroyed || !stream.writableNeedDrain)
      return;

    await new Promise<void>((resolve) => {
      const finish = () => {
        stream.removeListener("drain", finish);
        stream.removeListener("close", finish);
        resolve();
      };
      stream.once("drain", finish);
      stream.once("close", finish);
    });
  }

  /** Resolve cancellation as null and reject server or transport failures. */
  request<K extends keyof Results>(method: K,
    params: object,
    token?: CancellationToken): Promise<Results[K] | null> {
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
      this.pending.set(id, {
        resolve: (value) => resolve(value as Results[K] | null),
        reject, timer, cancellation
      });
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

  private fail(error: Error) {
    if (this.disposed)
      return;

    this.dispose(false);
    this.onError(error, true);
  }

  /** Wait for normal shutdown, forcing termination after 1.5 seconds. */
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

export { LanguageClient };
