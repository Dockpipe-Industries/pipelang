// SPDX-License-Identifier: Apache-2.0
#include "Tests.hpp"

using pipelang::sqlite::Connection;
using pipelang::sqlite::Value;

void Relocation(TestContext& context)
{
    const auto path = context.root / u8"résumé 試験.sqlite";
    const auto bytes = path.u8string();
    const std::string name(bytes.begin(), bytes.end());
    Require(Connection::OpenExisting(name, false).is_failure(), "missing Unicode database");
    Require(!std::filesystem::exists(path), "existing-only created a database");

    auto opened = Connection::Open(name, false);
    Require(opened.is_success(), "create Unicode database");
    auto database = opened.value();
    Require(database->Execute("CREATE TABLE records(value TEXT UNIQUE)").is_success(), "create table");
    const std::vector<Value> values{Value::Text("committed")};
    Require(database->Execute("INSERT INTO records VALUES(?)", values).is_success(), "insert committed value");
    Require(database->Execute("INSERT INTO records VALUES(?)", values).is_failure(), "unique constraint");
    Require(database->Begin().is_success(), "begin pending transaction");
    Require(database->Execute("DELETE FROM records").is_success(), "delete pending row");
    Require(database->Close().is_success(), "rollback on close");

    const auto moved = context.root / "moved.sqlite";
    std::filesystem::rename(path, moved);
    const auto existing = Connection::OpenExisting(context.Path("moved.sqlite"), false);
    Require(existing.is_success(), "reopen moved file");
    const auto rows = existing.value()->Query("SELECT value FROM records", {}, 1);
    Require(rows.is_success() && rows.value().size() == 1 && rows.value().front().values == values,
        "failed write and close preserved committed row");
    Require(existing.value()->Close().is_success(), "close moved database");
    Require(std::filesystem::remove(moved), "release database handles");
}
