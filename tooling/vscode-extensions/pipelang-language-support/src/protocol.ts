// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type { Envelope } from "./messages";
import path = require("path");
import { fileURLToPath } from "url";

const MAX_FRAME_BYTES = 4 * 1024 * 1024;
const MAX_DOCUMENT_BYTES = 1024 * 1024;
const MAX_HEADER_BYTES = 8192;

class FrameTooLargeError extends Error {}
class OutputQueueFullError extends Error {}

/** Normalize an editor URI for comparison with checked paths on disk. */
function fileIdentity(uri: { toString(): string }) {
  return path.normalize(fileURLToPath(uri.toString()));
}

/** Read bounded LSP frames. A malformed frame permanently stops this reader. */
class MessageReader<T extends Envelope = Envelope> {
  private buffer: Buffer = Buffer.alloc(0);
  private length: number | null = null;
  private failed = false;

  constructor(private readonly onMessage: (message: T) => void,
    private readonly onError: (error: Error) => void,
    private readonly maximumBytes = MAX_FRAME_BYTES) {}

  /** Consume a partial frame or multiple frames in arrival order. */
  push(chunk: Buffer) {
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
      this.onError(error instanceof Error ? error : new Error(String(error)));
    }
  }

  private drain() {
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

/** Send one JSON-RPC frame, rejecting oversized payloads and full output queues. */
function writeMessage(stream: NodeJS.WritableStream & { writableLength: number }, message: Envelope) {
  const body = Buffer.from(JSON.stringify(message), "utf8");
  if (body.length > MAX_FRAME_BYTES)
    throw new FrameTooLargeError("LSP output exceeds its byte limit");

  if (stream.writableLength > MAX_FRAME_BYTES * 2)
    throw new OutputQueueFullError("LSP output queue exceeds its byte limit");

  stream.write(Buffer.concat([Buffer.from(`Content-Length: ${body.length}\r\n\r\n`, "ascii"), body]));
}

export { MessageReader, writeMessage, fileIdentity, MAX_FRAME_BYTES, MAX_DOCUMENT_BYTES,
  FrameTooLargeError, OutputQueueFullError };
