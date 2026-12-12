-- Exercise the extracted server through Neovim's built-in incremental client.
local root = assert(vim.env.PIPELANG_EDITOR_PROOF)
local project = root .. "/project"
local app = project .. "/App.pipe"
local buffer = vim.fn.bufadd(app)
vim.fn.bufload(buffer)
vim.api.nvim_set_current_buf(buffer)
vim.bo[buffer].filetype = "pipelang"

local exit_status
local id = assert(vim.lsp.start({
    name = "pipelang",
    cmd = { vim.env.PIPELANG_EDITOR_NODE, root .. "/extension/language-server.js", "--stdio" },
    root_dir = project,
    init_options = {
        executablePath = vim.env.PIPELANG_MODELC,
        sourceRoots = { project },
    },
    flags = { allow_incremental_sync = true },
    on_exit = function(code, signal)
        exit_status = { code, signal }
    end,
}))
local client = assert(vim.lsp.get_client_by_id(id))

local function wait_for(description, predicate)
    assert(vim.wait(10000, predicate, 25), "Timed out waiting for " .. description)
end

local function check_definition()
    local response = assert(client:request_sync("textDocument/definition", {
        textDocument = { uri = vim.uri_from_bufnr(buffer) },
        position = { line = 4, character = 33 },
    }, 10000, buffer))
    local result = assert(response.result, vim.inspect(response))
    local location = result[1] or result
    assert(location.uri == vim.uri_from_fname(project .. "/Utility.pipe"), vim.inspect(result))
    assert(location.range.start.line == 3 and location.range.start.character == 27, vim.inspect(result))
end

local function edit(previous, replacement)
    local line = vim.api.nvim_buf_get_lines(buffer, 4, 5, false)[1]
    local start = assert(line:find(previous, 1, true)) - 1
    vim.api.nvim_buf_set_text(buffer, 4, start, 4, start + #previous, { replacement })
    assert(vim.bo[buffer].modified)
    assert(vim.fn.readfile(app)[5]:find("Utility.Read()", 1, true))
end

wait_for("initialization", function() return client.initialized end)
assert(client.server_capabilities.textDocumentSync.change == 2)
print("Neovim " .. tostring(vim.version()) .. ", server " .. client.server_info.version)
check_definition()
assert(#vim.diagnostic.get(buffer) == 0)
edit("Utility.Read()", '"wrong"')
wait_for("type error", function()
    return #vim.diagnostic.get(buffer, { lnum = 4, severity = vim.diagnostic.severity.ERROR }) > 0
end)
edit('"wrong"', "Utility.Read()")
-- Invalidation can clear the old version before the repaired analysis runs.
-- The definition response follows publication for the checked snapshot.
check_definition()
wait_for("diagnostic clearance after repair", function() return #vim.diagnostic.get(buffer) == 0 end)
client:stop()
wait_for("server exit", function() return exit_status ~= nil end)
assert(vim.deep_equal(exit_status, { 0, 0 }), vim.inspect(exit_status))
print("Neovim passed navigation, unsaved incremental error and repair, shutdown and exit")
