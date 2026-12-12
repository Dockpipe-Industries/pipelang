// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type { Diagnostic, Position, Range } from "vscode-languageserver-types";

export interface Settings {
  executablePath: string;
  sourceRoots: string[];
  timeoutMs: number;
  maxOutputBytes: number;
}

export interface Source {
  fileName: string;
  text: string;
}

export interface Snapshot extends Source {
  overlays?: Source[];
}

export interface SourceModule {
  source: string;
  path: string;
  fileName: string;
  name?: string;
}

export interface Span {
  offset: number;
  length: number;
}

export interface SourceSpan extends Span {
  path: string;
  module?: string;
}

export interface FileRange extends Range {
  file: string;
  kind?: string;
}

export interface Located {
  range: FileRange;
}

export interface Parameter {
  name: string;
  type: string;
}

export interface Signature {
  name?: string;
  qualified_name?: string;
  kind: string;
  return_type: string;
  parameters: Parameter[];
}

export interface Documentation {
  summary?: string;
  remarks?: string;
  returns?: string;
  example?: string;
  parameters: Record<string, string>;
  typeParameters: Record<string, string>;
  references: { label: string; target: FileRange }[];
}

export interface Declaration extends Located {
  id: string;
  kind: string;
  owner: string;
  type: string;
  signature: string;
  parameters: Parameter[];
  typeParameters: string[];
  documentation: Documentation;
}

interface CompilerDiagnostic extends SourceSpan {
  code: string;
  message: string;
}

export interface Graph {
  protocol: string;
  diagnostics: CompilerDiagnostic[];
  symbols: {
    id: string;
    kind: string;
    owner: string;
    type: string;
    path: string;
    name_offset: number;
    name_length: number;
    qualified_signature: string;
    parameters: Parameter[];
    type_parameters: string[];
    checked_identities: string[];
    documentation: {
      kind: "summary" | "remarks" | "returns" | "example" | "param" | "typeparam";
      name: string;
      text: string;
    }[];
    references: (Span & { spelling: string; status: string; target: string })[];
  }[];
}

interface Target extends SourceSpan {
  id: string;
  kind: string;
}

interface SymbolRow extends SourceSpan {
  kind: string;
  type: string;
  name: string;
  callable?: string;
  declaration?: boolean;
  declaration_path?: string;
  declaration_offset?: number;
  scope_start?: number;
  scope_end?: number;
  type_definition?: Target;
  definition?: Target;
}

interface MethodRow extends SourceSpan, Signature {
  name: string;
  id: string;
  source_id?: string;
  owner: string;
  module: string;
  constructor: boolean;
  rename_safe?: boolean;
  end_offset?: number;
  implementations?: Target[];
}

interface TypeRow extends SourceSpan {
  id: string;
  kind: string;
  type?: string;
  name: string;
  type_parameters?: string[];
}

interface CallRow extends SourceSpan {
  caller: string;
  callable: string;
  signature: Signature;
  targets?: string[];
  arguments?: Span[];
  argument_starts?: number[];
  open_paren?: number;
  close_paren?: number;
  definition?: Target;
}

export interface Fragment {
  path: string;
  name: string;
  imports: string[];
}

export interface CompilerReply {
  protocol: string;
  ok: boolean;
  diagnostics: CompilerDiagnostic[];
  symbols?: SymbolRow[];
  methods?: MethodRow[];
  types?: TypeRow[];
  calls?: CallRow[];
  documentation_graph?: Graph;
}

export interface IndexReply extends Omit<CompilerReply, "documentation_graph"> {
  fragments: Fragment[];
  documentation_graph?: string;
}

export interface FormatReply {
  protocol: string;
  ok: boolean;
  diagnostics: CompilerDiagnostic[];
  edits: (Span & { text: string })[];
}

interface Documented extends Located {
  documentation?: Documentation;
}

export interface CheckedSymbol extends Omit<SymbolRow, "definition">, Documented {
  definition?: FileRange;
  typeDefinition?: FileRange;
  scope?: Range;
  isDeclaration: boolean;
}

export interface Method extends Omit<MethodRow, "implementations">, Documented {
  extent?: Range;
  implementations: (Target & Located)[];
}

export interface Call extends Omit<CallRow, "arguments" | "definition">, Documented {
  arguments: Range[];
  argumentStarts?: Position[];
  openParen?: Position;
  closeParen?: Position;
  definition?: Target & Located;
}

export interface Analysis {
  symbols: CheckedSymbol[];
  diagnostics: (Diagnostic & { file?: string })[];
  semanticDiagnostics?: Analysis["diagnostics"];
  methods?: Method[];
  types?: (TypeRow & Documented)[];
  calls?: Call[];
  documentationDeclarations?: Declaration[];
  documentationReferences?: { range: FileRange; target: FileRange }[];
  documentationReferencesComplete?: boolean;
  uncheckedCallerModules?: Set<string>;
  sources?: Source[];
}
