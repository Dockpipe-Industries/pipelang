# PipeLang.Signing 0.1.0

Import `PipeLang.Signing` from the installed SDK. Supply valid certificate common names from an isolated keychain to `DeveloperId.Select(team, role, names)`, once per required role. Selection fails on duplicates, even if the names are identical.

Pass the submission ID and status from the same completed notarytool request to `Notarization.TicketOperations`. Propagate failure before publication. Use false for standalone executables and true for stapled bundles, installers and disk images. Run every returned operation in order on the corresponding target, stopping on failure. An empty successful list still requires acceptance.

The caller owns Apple tool execution, credentials, payload formats and release ordering. No key material is used by the library.
