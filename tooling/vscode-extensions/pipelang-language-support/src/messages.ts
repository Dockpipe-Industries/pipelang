// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type * as L from "vscode-languageserver-types";
import type { Settings } from "./analysis";

export type RequestId = string | number;

export interface Envelope {
  jsonrpc?: string;
  id?: RequestId;
  method?: string;
  params?: unknown;
  result?: unknown;
  error?: { code: number; message: string };
}

export interface HierarchyItem extends L.CallHierarchyItem {
  data: { analysisUri: string; id: string; ids: string[] };
}

export interface WorkspaceEdit {
  documentChanges: {
    textDocument: { uri: string; version: number | null };
    edits: L.TextEdit[];
  }[];
}

interface Signature {
  label: string;
  documentation?: L.MarkupContent;
  parameters: { label: string; documentation?: L.MarkupContent }[];
}

export interface Results {
  initialize: { capabilities: { textDocumentSync: { change: number } } };
  shutdown: null;
  "textDocument/hover": { contents: L.MarkupContent; range: L.Range };
  "textDocument/definition": L.Location;
  "textDocument/declaration": L.Location;
  "textDocument/typeDefinition": L.Location;
  "textDocument/implementation": L.Location[];
  "textDocument/references": L.Location[];
  "textDocument/prepareRename": { range: L.Range; placeholder: string };
  "textDocument/rename": WorkspaceEdit;
  "textDocument/documentSymbol": L.DocumentSymbol[];
  "textDocument/completion": L.CompletionItem[];
  "textDocument/semanticTokens/full": L.SemanticTokens;
  "textDocument/inlayHint": (L.InlayHint & { label: string })[];
  "textDocument/foldingRange": L.FoldingRange[];
  "textDocument/formatting": L.TextEdit[];
  "textDocument/rangeFormatting": L.TextEdit[];
  "textDocument/codeAction": { title: string; edit: WorkspaceEdit }[];
  "textDocument/prepareCallHierarchy": HierarchyItem[];
  "textDocument/signatureHelp": { activeSignature: number; activeParameter: number; signatures: Signature[] };
  "callHierarchy/incomingCalls": { from: HierarchyItem; fromRanges: L.Range[] }[];
  "callHierarchy/outgoingCalls": { to: HierarchyItem; fromRanges: L.Range[] }[];
  "workspace/symbol": L.SymbolInformation[];
}

export type Notification =
  | [method: "textDocument/publishDiagnostics", params: { uri: string; version?: number; diagnostics: L.Diagnostic[] }]
  | [method: "pipelang/documentResyncRequired", params: { uri: string; version: number; reopen: boolean }]
  | [method: "window/logMessage", params: { type: number; message: string }];

export interface QueryOptions {
  options?: L.FormattingOptions;
  context?: { includeDeclaration: boolean };
  range?: L.Range;
  newName?: string;
}

export interface RequestParams extends QueryOptions {
  textDocument?: { uri: string; version?: number; text?: string; languageId?: string };
  contentChanges?: { range?: L.Range; text: string }[];
  position?: L.Position;
  item?: HierarchyItem;
  id?: RequestId;
  query?: string;
  initializationOptions?: Partial<Settings>;
  settings?: Partial<Settings> & { pipelang?: Partial<Settings> };
}

export interface Request extends Envelope {
  method: string;
  params?: RequestParams;
}
