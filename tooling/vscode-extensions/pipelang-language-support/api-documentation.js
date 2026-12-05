// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const { pathToFileURL } = require("url");

function escapeMarkdown(text) {
  return text.replace(/[\\`*_{}\[\]()<>#+\-.!|~&]/g, "\\$&");
}

function documentationText(text) {
  return { kind: "markdown", value: escapeMarkdown(text) };
}

function referenceLink(reference) {
  const uri = pathToFileURL(reference.target.file);
  const { line, character } = reference.target.start;
  uri.hash = `L${line + 1},${character + 1}`;
  const href = uri.href.replaceAll("(", "%28").replaceAll(")", "%29");
  return `[${escapeMarkdown(reference.label)}](${href})`;
}

function documentationMarkdown(documentation, includeParameters) {
  const paragraphs = [];
  if (documentation.summary)
    paragraphs.push(escapeMarkdown(documentation.summary));
  if (documentation.remarks)
    paragraphs.push(escapeMarkdown(documentation.remarks));
  if (includeParameters) {
    for (const [name, description] of Object.entries(documentation.parameters || {}))
      paragraphs.push(`**${escapeMarkdown(name)}** — ${escapeMarkdown(description)}`);
  }
  if (documentation.returns)
    paragraphs.push(`**Returns** — ${escapeMarkdown(documentation.returns)}`);
  if (documentation.references?.length)
    paragraphs.push(`**See also** — ${documentation.references.map(referenceLink).join(", ")}`);

  return paragraphs.join("\n\n");
}

module.exports = { documentationMarkdown, documentationText };
