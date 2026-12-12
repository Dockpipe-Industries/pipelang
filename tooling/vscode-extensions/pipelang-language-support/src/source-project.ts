// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type { Source } from "./analysis";
import type { Position } from "vscode-languageserver-types";
import fs = require("fs/promises");
import { createReadStream } from "fs";
import path = require("path");

const MAX_SOURCE_BYTES = 3 * 1024 * 1024;
const MAX_FILES = 4096;
const MAX_ENTRIES = 32768;
const MAX_DEPTH = 32;

async function readSourceBytes(fileName: string, maximumBytes: number, signal?: AbortSignal) {
  const metadata = await fs.lstat(fileName);
  if (!metadata.isFile() || metadata.isSymbolicLink())
    throw new Error("PipeLang source must be a regular file");
  if (metadata.size > maximumBytes)
    throw new Error("PipeLang editor source byte limit exceeded");

  const chunks = [];
  let used = 0;
  const options = { highWaterMark: 65536, signal };
  for await (const chunk of createReadStream(fileName, options)) {
    used += chunk.length;
    if (used > maximumBytes)
      throw new Error("PipeLang editor source byte limit exceeded");
    chunks.push(chunk);
  }
  return Buffer.concat(chunks);
}

async function collectSources(document: Source,
  roots: string[],
  overlays: Source[] = [],
  signal?: AbortSignal) {
  const sources = new Map<string, { source: string; path: string }>();
  let entries = 0;
  let bytes = 0;
  function admit(identity: string, fileName: string, text: string) {
    if (sources.has(identity))
      return;
    if (sources.size >= MAX_FILES)
      throw new Error("PipeLang source fragment limit exceeded");

    bytes += Buffer.byteLength(text, "utf8");
    if (bytes > MAX_SOURCE_BYTES)
      throw new Error("PipeLang editor source byte limit exceeded");

    sources.set(identity, { source: text, path: fileName });
  }

  const live = new Map<string, Source>();
  for (const item of [...overlays, document]) {
    signal?.throwIfAborted();
    const identity = await fs.realpath(item.fileName).catch((error) => {
      if (error.code !== "ENOENT")
        throw error;

      return path.normalize(item.fileName);
    });
    live.set(identity, item);
  }
  async function visit(directory: string, depth: number) {
    if (signal?.aborted)
      throw new Error("PipeLang source discovery cancelled");
    if (depth > MAX_DEPTH)
      throw new Error("PipeLang source directory depth limit exceeded");

    const reader = await fs.opendir(directory);
    for await (const entry of reader) {
      signal?.throwIfAborted();
      if (++entries > MAX_ENTRIES)
        throw new Error("PipeLang source directory entry limit exceeded");
      if (entry.isSymbolicLink())
        throw new Error("PipeLang source roots cannot contain symbolic links");

      const fileName = path.join(directory, entry.name);
      if (entry.isDirectory()) {
        await visit(fileName, depth + 1);
      } else if (entry.isFile() && path.extname(entry.name) === ".pipe") {
        if (sources.has(fileName))
          continue;

        if (live.has(fileName)) {
          const metadata = await fs.lstat(fileName);
          if (!metadata.isFile() || metadata.isSymbolicLink())
            throw new Error("PipeLang source must be a regular file");

          const item = live.get(fileName)!;
          admit(fileName, item.fileName, item.text);
        } else {
          const contents = await readSourceBytes(fileName, MAX_SOURCE_BYTES - bytes, signal);
          admit(fileName, fileName, contents.toString("utf8"));
        }
      }
    }
  }

  for (const root of roots) {
    if (!path.isAbsolute(root) || path.normalize(root) !== root || await fs.realpath(root)
      !== root)
      throw new Error("PipeLang sourceRoots must be canonical absolute directories without symbolic links");

    await visit(root, 0);
  }

  // Unsaved files are admitted only inside explicit roots, plus the requested file.
  for (const [identity, item] of live) {
    if (item.fileName === document.fileName || roots.some((root) => {
      const relative = path.relative(root, identity);
      return relative && !relative.startsWith(`..${path.sep}`) && relative !== ".." && !path.isAbsolute(relative);
    })) admit(identity, item.fileName, item.text);
  }

  return [...sources.values()].sort((left, right) => left.path.localeCompare(right.path));
}

function createSourceIndex(source: string) {
  const bytes = Buffer.from(source, "utf8");
  const checkpoints = [{ offset: 0, line: 0, character: 0 }];
  let offset = 0;
  let line = 0;
  let character = 0;
  for (let index = 0; index < source.length;) {
    const codepoint = source.codePointAt(index)!;
    const width = codepoint > 0xffff ? 2 : 1;
    let byteCount;
    if (codepoint < 0x80)
      byteCount = 1;
    else if (codepoint < 0x800)
      byteCount = 2;
    else if (codepoint < 0x10000)
      byteCount = 3;
    else
      byteCount = 4;

    offset += byteCount;
    index += width;
    if (codepoint === 10) {
      ++line;
      character = 0;
    } else {
      character += width;
    }
    if (offset - checkpoints[checkpoints.length - 1].offset >= 256)
      checkpoints.push({ offset, line, character });
  }

  const positions = new Map<number, Position>();
  function positionAt(byteOffset: number) {
    const target = Math.min(bytes.length, Math.max(0, byteOffset));
    if (positions.has(target))
      return positions.get(target)!;

    let low = 0;
    let high = checkpoints.length;
    while (low + 1 < high) {
      const middle = Math.floor((low + high) / 2);
      if (checkpoints[middle].offset <= target)
        low = middle;
      else
        high = middle;
    }
    const checkpoint = checkpoints[low];
    const suffix = bytes.subarray(checkpoint.offset, target).toString("utf8").split("\n");
    const position = { line: checkpoint.line + suffix.length - 1,
      character: suffix.length === 1 ? checkpoint.character + suffix[0].length : suffix[suffix.length - 1].length };
    positions.set(target, position);
    return position;
  }
  return { position: positionAt, range: (start: number, length = 1) => ({ start: positionAt(start), end: positionAt(start + Math.max(0, length)) }) };
}

function sourcePosition(source: string, byteOffset: number) {
  const prefix = Buffer.from(source, "utf8").subarray(0, Math.max(0, byteOffset)).toString("utf8");
  const lines = prefix.split("\n");
  return { line: lines.length - 1, character: lines[lines.length - 1].length };
}

function sourceRange(source: string, offset: number, length = 1) {
  return { start: sourcePosition(source, offset), end: sourcePosition(source, offset + Math.max(0, length)) };
}

function sourceOffset(source: string, position: Position) {
  if (!Number.isSafeInteger(position?.line) || position.line < 0 || !Number.isSafeInteger(position.character) || position.character < 0)
    throw new Error("Invalid UTF-16 source position");

  let start = 0;
  for (let line = 0; line < position.line; ++line) {
    const end = source.indexOf("\n", start);
    if (end < 0)
      throw new Error("Source position exceeds document line count");
    start = end + 1;
  }
  let end = source.indexOf("\n", start);
  if (end < 0)
    end = source.length;
  if (end > start && source[end - 1] === "\r")
    --end;
  if (position.character > end - start)
    throw new Error("Source position exceeds line length");

  return Buffer.byteLength(source.slice(0, start + position.character), "utf8");
}

export { collectSources, readSourceBytes, sourcePosition, sourceRange, sourceOffset, createSourceIndex };
