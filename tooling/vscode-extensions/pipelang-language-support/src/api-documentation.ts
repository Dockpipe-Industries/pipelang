// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type * as M from "./analysis";
import type * as L from "vscode-languageserver-types";
import { pathToFileURL } from "url";

const DOCUMENTATION_PROTOCOL = "pipelang.documentation-graph.v1";

function normalizeDocumentationGraph(graph: M.Graph | undefined,
  sourceRange: (path: string, offset: number, length: number) => M.FileRange | undefined) {
  const declarations: M.Declaration[] = [];
  const aliases = new Map<string, M.Documentation>();
  const references: { range: M.FileRange; target: M.FileRange }[] = [];
  if (graph?.protocol !== DOCUMENTATION_PROTOCOL)
    return { declarations, aliases, references };

  const byId = new Map<string, M.Declaration>();
  for (const row of graph.symbols) {
    const range = sourceRange(row.path, row.name_offset, row.name_length);
    if (!range)
      continue;

    const documentation: M.Documentation = { parameters: Object.create(null), typeParameters: Object.create(null), references: [] };
    for (const section of row.documentation) {
      if (section.kind === "param")
        documentation.parameters[section.name] = section.text;
      else if (section.kind === "typeparam")
        documentation.typeParameters[section.name] = section.text;
      else if (["summary", "remarks", "returns", "example"].includes(section.kind))
        documentation[section.kind] = section.text;
    }
    const symbol = { id: row.id, kind: row.kind, owner: row.owner, type: row.type, signature: row.qualified_signature,
      parameters: row.parameters, typeParameters: row.type_parameters, range, documentation };
    byId.set(row.id, symbol);
    declarations.push(symbol);
    for (const identity of row.checked_identities)
      aliases.set(identity, documentation);
  }

  for (const row of graph.symbols) {
    const symbol = byId.get(row.id);
    if (!symbol)
      continue;

    for (const reference of row.references) {
      const target = reference.status === "resolved" && byId.get(reference.target)?.range;
      if (!target)
        continue;

      symbol.documentation.references.push({ label: reference.spelling, target });
      const range = sourceRange(row.path, reference.offset, reference.length);
      if (range)
        references.push({ range, target });
    }
  }

  return { declarations, aliases, references };
}

function escapeMarkdown(text: string) {
  return text.replace(/[\\`*_{}\[\]()<>#+\-.!|~&]/g, "\\$&");
}

function documentationText(text: string): L.MarkupContent {
  return { kind: "markdown", value: escapeMarkdown(text) };
}

function referenceLink(reference: M.Documentation['references'][number]) {
  const uri = pathToFileURL(reference.target.file);
  const { line, character } = reference.target.start;
  uri.hash = `L${line + 1},${character + 1}`;
  const href = uri.href.replaceAll("(", "%28").replaceAll(")", "%29");
  return `[${escapeMarkdown(reference.label)}](${href})`;
}

function documentationMarkdown(documentation: M.Documentation, includeParameters: boolean) {
  const paragraphs = [];
  if (documentation.summary)
    paragraphs.push(escapeMarkdown(documentation.summary));
  if (documentation.remarks)
    paragraphs.push(escapeMarkdown(documentation.remarks));
  if (includeParameters) {
    for (const [name, description] of Object.entries(documentation.parameters || {}))
      paragraphs.push(`**${escapeMarkdown(name)}** — ${escapeMarkdown(description)}`);
    for (const [name, description] of Object.entries(documentation.typeParameters || {}))
      paragraphs.push(`**${escapeMarkdown(name)}** — ${escapeMarkdown(description)}`);
  }
  if (documentation.returns)
    paragraphs.push(`**Returns** — ${escapeMarkdown(documentation.returns)}`);
  if (documentation.example)
    paragraphs.push(`**Example** — ${escapeMarkdown(documentation.example)}`);
  if (documentation.references?.length)
    paragraphs.push(`**See also** — ${documentation.references.map(referenceLink).join(", ")}`);

  return paragraphs.join("\n\n");
}

export { DOCUMENTATION_PROTOCOL, normalizeDocumentationGraph, documentationMarkdown, documentationText };
