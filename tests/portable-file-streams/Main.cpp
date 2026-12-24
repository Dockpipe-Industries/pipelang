// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../PrivateOwner.hpp"
#include "Model.hpp"
#include <pipelang/io/FileAdapter.hpp>
#include <pipelang/io/ExistingFileAppendAdapter.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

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
