// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const path = require("path");
const { fileURLToPath } = require("url");

const MAX_FRAME_BYTES = 4 * 1024 * 1024;
const MAX_DOCUMENT_BYTES = 1024 * 1024;
const MAX_HEADER_BYTES = 8192;

class FrameTooLargeError extends Error {}
class OutputQueueFullError extends Error {}

function fileIdentity(uri) {
  return path.normalize(fileURLToPath(uri.toString()));
}

class MessageReader {
  constructor(onMessage, onError, maximumBytes = MAX_FRAME_BYTES) {
    this.onMessage = onMessage;
    this.onError = onError;
    this.maximumBytes = maximumBytes;
    this.buffer = Buffer.alloc(0);
    this.length = null;
    this.failed = false;
  }

  push(chunk) {
    if (this.failed)
      return;

    try {
      // Consume chunks incrementally so multiple valid frames cannot bypass the cap.
      for (let offset = 0; offset < chunk.length;) {
        const limit = this.length === null ? MAX_HEADER_BYTES : this.length;
        const available = Math.max(1, limit - this.buffer.length);
        const count = Math.min(available, chunk.length - offset);
        this.buffer = Buffer.concat([this.buffer, chunk.subarray(offset, offset + count)]);
        offset += count;
        this.drain();
      }
    } catch (error) {
      this.failed = true;
      this.buffer = Buffer.alloc(0);
      this.onError(error);
    }
  }

  drain() {
    while (true) {
      if (this.length === null) {
        const boundary = this.buffer.indexOf("\r\n\r\n");
        if (boundary < 0) {
          if (this.buffer.length >= MAX_HEADER_BYTES)
            throw new Error("LSP header exceeds its byte limit");
          return;
        }

        const headers = this.buffer.subarray(0, boundary).toString("ascii").split("\r\n");
        const lengths = headers.filter((line) => /^Content-Length:/i.test(line));
        if (lengths.length !== 1 || !/^Content-Length: *[0-9]+ *$/i.test(lengths[0]))
          throw new Error("LSP requires exactly one Content-Length header");

        this.length = Number(lengths[0].split(":")[1]);
        if (!Number.isSafeInteger(this.length)
          || this.length < 2 || this.length > this.maximumBytes)
          throw new Error("LSP frame exceeds its byte limit");

        this.buffer = this.buffer.subarray(boundary + 4);
      }

      if (this.buffer.length < this.length)
        return;

      const body = this.buffer.subarray(0, this.length);
      this.buffer = this.buffer.subarray(this.length);
      this.length = null;
      const message = JSON.parse(body.toString("utf8"));
      if (!message || message.jsonrpc !== "2.0" || typeof message !== "object")
        throw new Error("Invalid JSON-RPC message");

      this.onMessage(message);
    }
  }
}

function writeMessage(stream, message) {
  const body = Buffer.from(JSON.stringify(message), "utf8");
  if (body.length > MAX_FRAME_BYTES)
    throw new FrameTooLargeError("LSP output exceeds its byte limit");

  if (stream.writableLength > MAX_FRAME_BYTES * 2)
    throw new OutputQueueFullError("LSP output queue exceeds its byte limit");

  stream.write(Buffer.concat([Buffer.from(`Content-Length: ${body.length}\r\n\r\n`, "ascii"), body]));
}

module.exports = { MessageReader, writeMessage, fileIdentity, MAX_FRAME_BYTES, MAX_DOCUMENT_BYTES,
  FrameTooLargeError, OutputQueueFullError };
