// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Model.hpp"
#include "../PrivateOwner.hpp"
#include <pipelang/io/AtomicReplacementAdapter.hpp>
#include <pipelang/io/FileAdapter.hpp>
#include <pipelang/io/ExclusiveOutputAdapter.hpp>
#include <pipelang/io/ExistingFileAppendAdapter.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace fs = std::filesystem;
namespace api = portable_io::source::PipeLang::IO;
#ifdef PIPELANG_FILE_STREAMS_SDK_CRYPTO
using Files = pipelang::io::FileAdapter<api::FileStreams, api::CapturedFile, api::FileDigest,
    api::FileIdentity, api::IoFailure, api::OutputEffect>;
#else
namespace crypto = portable_io::source::PipeLang::Crypto;
using Files = pipelang::io::FileAdapter<api::FileStreams, api::CapturedFile, api::FileDigest,
    api::FileIdentity, api::IoFailure, api::OutputEffect, crypto::Sha256Streams,
    crypto::CryptoFailure, crypto::Sha256Digest>;
#endif

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}


void checkAppend(const fs::path& root, const std::string& prefix)
{
    using Append = pipelang::io::ExistingFileAppendAdapter<api::ExistingFileAppend, api::AppendFileState,
        api::FileIdentity, api::IoFailure, api::OutputEffect>;
    const auto target = root / "append.bin";
    std::ofstream(target, std::ios::binary) << "abc";
#ifdef _WIN32
    assignPrivateOwner(target);
#else
    fs::permissions(target, fs::perms::owner_read | fs::perms::owner_write);
#endif
    Append writer(prefix, pipelang::io::PathProfile{4096, 64, 4096});
    const auto initial = writer.InspectAppendTarget("append.bin", 6, {});
    require(initial.is_success() && initial.value().byteCount == 3, "append inspection");
    const auto fragment = pipelang::model::ByteBuffer::FromUtf8("def");
    pipelang::model::CancellationSource stop;
    stop.cancel();
    require(writer.AppendExistingFile("append.bin", initial.value(), 6, fragment, stop.token()).is_cancelled(),
            "cancelled append");
    require(writer.AppendExistingFile("append.bin", initial.value(), 5, fragment, {}).is_failure(), "append limit");
    const auto updated = writer.AppendExistingFile("append.bin", initial.value(), 6, fragment, {});
    require(updated.is_success() && updated.value().byteCount == 6, "append extent");
    const auto stale = writer.AppendExistingFile("append.bin", initial.value(), 12, fragment, {});
    require(stale.is_failure() && stale.error().code == "io.append_stale", "stale append");
    const auto observed = writer.InspectAppendTarget("append.bin", 6, {});
    require(observed.is_success() && observed.value().identity.revision == updated.value().identity.revision,
            "append revision after close");
    fs::create_hard_link(target, root / "second-name");
    require(writer.InspectAppendTarget("append.bin", 6, {}).is_failure(), "append hard link");
    fs::remove(root / "second-name");
    std::ifstream stream(target, std::ios::binary);
    std::string content;
    std::getline(stream, content);
    require(content == "abcdef", "unexpected append effects");
}

void checkReplacement(const fs::path& root, const std::string& prefix)
{
    using Replace = pipelang::io::AtomicReplacementAdapter<api::AtomicFileReplacement,
        api::FileIdentity, api::IoFailure, api::OutputEffect>;
    const auto stage = root / "stage";
    const auto source = stage / "ready";
    const auto destination = root / "published";
    fs::create_directory(stage);
    std::ofstream(source, std::ios::binary) << "new bytes";
    std::ofstream(destination, std::ios::binary) << "old";
#ifdef _WIN32
    assignPrivateOwner(stage);
    assignPrivateOwner(source);
#else
    fs::permissions(stage, fs::perms::owner_all);
    fs::permissions(source, fs::perms::owner_read | fs::perms::owner_write);
#endif
    pipelang::io::PathProfile profile{4096, 64, 4096};
    Files reader(prefix, profile);
    Replace writer(prefix, "stage", profile);
    const auto digest = reader.DigestFile("stage/ready", 9, {});
    require(digest.is_success(), "staged replacement digest");
    const auto& identity = digest.value().identity;
    auto stale = identity;
    stale.revision += "stale";
    require(writer.ReplaceFile("ready", "published", stale, 9, {}).is_failure(), "stale replacement");
    pipelang::model::CancellationSource stop;
    stop.cancel();
    require(writer.ReplaceFile("ready", "published", identity, 9, stop.token()).is_cancelled(), "cancelled replacement");
    require(fs::file_size(destination) == 3 && fs::file_size(source) == 9, "replacement refusal changed files");
    const auto result = writer.ReplaceFile("ready", "published", identity, 9, {});
    require(result.is_success() && result.value() == api::OutputEffect::Committed, "atomic replacement");
    const auto published = reader.DigestFile("published", 9, {});
    require(!fs::exists(source) && published.is_success() && published.value().sha256 == digest.value().sha256 &&
            published.value().identity.objectId == identity.objectId, "replacement content and identity");
}

void checkExclusive(const std::string& prefix)
{
#ifdef PIPELANG_FILE_STREAMS_SDK_CRYPTO
    using Writer = pipelang::io::ExclusiveOutputAdapter<api::ExclusiveFileOutput, api::FileDigest,
        api::FileIdentity, api::IoFailure, api::OutputEffect>;
#else
    using Writer = pipelang::io::ExclusiveOutputAdapter<api::ExclusiveFileOutput, api::FileDigest,
        api::FileIdentity, api::IoFailure, api::OutputEffect, crypto::Sha256Streams,
        crypto::CryptoFailure, crypto::Sha256Digest>;
#endif
    const pipelang::io::PathProfile profile{4096, 64, 4096};
    Writer writer(prefix, profile);
    Writer competitor(prefix, profile);
    const auto output = writer.BeginExclusiveOutput("output.bin", 3, {});
    require(output.is_success(), "create exclusive output");
    const auto rejected = competitor.BeginExclusiveOutput("output.bin", 3, {});
    require(rejected.is_failure() && rejected.error().code == "io.output_exists", "exclusive collision");
    const auto fragment = pipelang::model::ByteBuffer::FromUtf8("a");
    require(writer.AppendOutput(output.value(), fragment, {}).is_success(), "first fragment");
    const auto other = writer.BeginExclusiveOutput("other.bin", 1, {});
    require(other.is_success(), "second output");
    require(writer.AppendOutput(other.value(), fragment, {}).is_success(), "interleaved fragment");
    require(writer.AppendOutput(output.value(), pipelang::model::ByteBuffer::FromUtf8("bc"), {}).is_success(),
            "second fragment");
    const auto digest = writer.CommitOutput(output.value(), {});
    require(digest.is_success() && digest.value().byteCount == 3 &&
            digest.value().sha256 == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
            "exclusive output SHA-256");
    require(writer.AppendOutput(other.value(), fragment, {}).is_failure(), "output quota");
    const auto pending = writer.BeginExclusiveOutput("cancel.bin", 3, {});
    require(pending.is_success(), "pending output");
    pipelang::model::CancellationSource stop;
    stop.cancel();
    require(writer.AppendOutput(pending.value(), fragment, stop.token()).is_cancelled(), "output cancellation");
    Files reader(prefix, profile);
    const auto observed = reader.DigestFile("output.bin", 3, {});
    require(observed.is_success() && observed.value().sha256 == digest.value().sha256 &&
            observed.value().identity.revision == digest.value().identity.revision, "exclusive output readback");
}

void checkNativeAliases(Files& files, const fs::path& root, const fs::path& input,
                        const api::FileDigest& original)
{
    for (const auto& name : {fs::path(u8"Résumé file"), fs::path(u8"re\u0301sume\u0301 file")}) {
        const auto utf8 = name.generic_u8string();
        const auto alias = files.DigestFile(std::string(utf8.begin(), utf8.end()), 131089, {});
        if (fs::exists(root / name)) {
            require(fs::equivalent(input, root / name), "unexpected native alias target");
            require(alias.is_success() && alias.value().identity.objectId == original.identity.objectId &&
                alias.value().sha256 == original.sha256, "native alias changed identity");
        } else {
            require(alias.is_failure(), "invented a filesystem alias");
        }
    }
}

void checkDirectorySwap(Files& files, const fs::path& root)
{
    const auto directory = root / "component";
    const auto moved = root / "held";
    fs::create_directory(directory);
    std::ofstream(directory / "data", std::ios::binary) << "old";
    auto snapshot = files.CaptureSnapshot("component/data", 3, {});
    require(snapshot.is_success(), "component snapshot");
    const auto id = snapshot.value().snapshotId;
    std::error_code renameError;
    std::thread rename([&] {
        fs::rename(directory, moved, renameError);
    });
    const auto read = files.ReadSnapshot(id, 0, 3);
    rename.join();
    require(read.is_success() && read.value().length() == 3 && read.value().at(0) == 'o',
        "rename changed captured data");
    require(!renameError, "could not move the component after capture");
    fs::create_directory(directory);
    std::ofstream(directory / "data", std::ios::binary) << "new";
    const auto replacement = files.DigestFile("component/data", 3, {});
    require(replacement.is_success() &&
        replacement.value().identity.objectId != snapshot.value().file.identity.objectId,
        "replacement reused held identity");
    require(files.CloseSnapshot(id).is_success(), "release component snapshot");
}

int main(int argc, char** argv)
{
    try {
        require(argc == 2 || argc == 3, "select a new private directory and optional redirected root");
        const auto root = fs::path(argv[1]);
        require(root.is_absolute() && fs::create_directory(root), "fixture root");
        const auto input = root / u8"résumé file";
        std::ofstream(input, std::ios::binary) << std::string(131089, 'x');
        const auto prefix = root.generic_u8string();
        checkAppend(root, std::string(prefix.begin(), prefix.end()));
        checkReplacement(root, std::string(prefix.begin(), prefix.end()));
        checkExclusive(std::string(prefix.begin(), prefix.end()));
        {
            auto files = std::make_shared<Files>(std::string(prefix.begin(), prefix.end()),
                pipelang::io::PathProfile{4096, 64, 4096});
            portable_io::source::Portable::Capture consumer(files);
            const auto invocation = consumer.Run({});
            require(invocation.is_success(), "model execution");
            const auto& digest = invocation.value();
            require(digest.is_success() && digest.value().byteCount == 131089 &&
                digest.value().sha256 == "e3c33f1a7c00a23610a13fa6b862df2882931be5b0262aeada7a47e282f1c679",
                "multi-buffer digest");
            checkNativeAliases(*files, root, input, digest.value());
            checkDirectorySwap(*files, root);
            require(files->DigestFile("résumé file", 131088, {}).is_failure(), "byte limit");
            require(files->DigestFile("../escape", 32, {}).is_failure(), "ancestor traversal");
            pipelang::model::CancellationSource stop;
            stop.cancel();
            require(files->CaptureSnapshot("résumé file", 131089, stop.token()).is_cancelled(), "cancelled capture");

            auto snapshot = files->CaptureSnapshot("résumé file", 131089, {});
            require(snapshot.is_success() && snapshot.value().file.sha256 == digest.value().sha256, "snapshot");
            const auto id = snapshot.value().snapshotId;
            fs::rename(input, root / "original");
            std::ofstream(input, std::ios::binary) << "new";
            const auto replacement = files->DigestFile("résumé file", 3, {});
            require(replacement.is_success() &&
                replacement.value().identity.objectId != digest.value().identity.objectId, "replacement identity");
            const auto tail = files->ReadSnapshot(id, 131072, 17);
            require(tail.is_success() && tail.value().length() == 17 && tail.value().at(16) == 'x', "snapshot tail");
            require(files->CloseSnapshot(id).is_success(), "snapshot cleanup");
            require(files->ReadSnapshot(id, 0, 1).is_failure(), "closed snapshot");
#ifndef _WIN32
            fs::create_symlink(input, root / "redirect");
            require(files->DigestFile("redirect", 3, {}).is_failure(), "link traversal");
#else
            require(files->DigestFile("original:stream", 3, {}).is_failure(), "named stream");
#endif
            fs::rename(root, root.string() + "-moved");
            fs::create_directory(root);
            std::ofstream(root / "original", std::ios::binary) << "replacement root";
            require(files->DigestFile("original", 131089, {}).is_failure(), "replaced root");
        }
        if (argc == 3) {
            const auto redirected = fs::path(argv[2]).generic_u8string();
            Files rejected(std::string(redirected.begin(), redirected.end()),
                pipelang::io::PathProfile{4096, 64, 4096});
            require(rejected.DigestFile("readable", 3, {}).is_failure(), "redirected root");
        }
        const auto& usage = pipelang::io::detail::budget;
        require(usage.descriptors == 0 && usage.operations == 0 && usage.snapshots == 0 &&
            usage.owners == 0 && usage.bytes == 0, "resource cleanup");
        std::cout << "Installed file stream contracts passed\n";
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
