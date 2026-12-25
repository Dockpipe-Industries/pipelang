// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#ifdef _WIN32
#include "WindowsPrivateFile.hpp"
#include <cstring>
#ifdef ReplaceFile
#undef ReplaceFile
#endif
#endif
#include "LinuxFiles.hpp"

#include <memory>
#include <new>
#include <utility>

namespace pipelang::io {

template<class Contract, class Identity, class Failure, class Effect>
class AtomicReplacementAdapter final : public Contract {
    template<class Value>
    using Result = pipelang::model::Result<Value, Failure>;
    using Token = pipelang::model::CancellationToken;
    using Reservation = detail::Reservation;

public:
    AtomicReplacementAdapter(const std::string& absoluteRoot, const std::string& stagingComponent,
                              PathProfile profile)
        : profile_(profile) {
        try {
            detail::Work work(profile.maximumSystemCalls);
            const auto names = detail::components(absoluteRoot, true, profile);
            const auto stagingName = leafName(stagingComponent);
            owner_ = std::make_unique<Reservation>(Reservation::Kind::Owner);
            descriptors_ = std::make_unique<Reservation>(Reservation::Kind::Descriptors, names.size() + 2);
            root_.directories.reserve(names.size() + 1);
            root_.append(detail::volumeParent, detail::volumeName(absoluteRoot), {}, work);
            for (const auto& name : names)
                root_.append(root_.last(), name, {}, work);

            staging_.directories.reserve(1);
            staging_.append(root_.last(), stagingName, {}, work);
            verifyDirectories({}, work);
        } catch (const detail::Error& error) {
            startupError_ = error.what();
            retire();
        } catch (const std::bad_alloc&) {
            startupError_ = "io.memory_limit";
            retire();
        }
    }

    ~AtomicReplacementAdapter() override { retire(); }
    AtomicReplacementAdapter(const AtomicReplacementAdapter&) = delete;
    AtomicReplacementAdapter& operator=(const AtomicReplacementAdapter&) = delete;

    Result<Effect> ReplaceFile(std::string stagedName, std::string destinationName,
                               Identity stagedIdentity, std::int64_t stagedBytes, Token token) override {
        auto effect = Effect::NoDurableOutput;
        if (token.is_cancelled())
            return Result<Effect>::Cancelled(failure("io.cancelled", effect));

        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock())
            return Result<Effect>::Failure(failure("io.busy", effect));
        if (!startupError_.empty())
            return Result<Effect>::Failure(failure(startupError_, effect));

        std::unique_ptr<Reservation> operation;
        std::unique_ptr<Reservation> descriptor;
        detail::Descriptor leaf;
        try {
            detail::Work work(profile_.maximumSystemCalls);
            const auto source = leafName(stagedName);
            const auto destination = leafName(destinationName);
            const auto& stagingName = staging_.directories.front().name;
            if (destination == stagingName)
                throw detail::Error("io.replacement_destination");
            if (stagedBytes < 0 || stagedBytes > 33554432)
                throw detail::Error("io.invalid_limit");

            operation = std::make_unique<Reservation>(Reservation::Kind::Operation);
            descriptor = std::make_unique<Reservation>(Reservation::Kind::Descriptors);
            verifyDirectories(token, work);
            detail::Metadata named{};
            detail::namedStat(staging_.last(), source, named, token, work);
            if (!privateRegular(named))
                throw detail::Error("io.replacement_source_type");

#ifdef _WIN32
            detail::checkCancelled(token);
            work.attempt();
            leaf = detail::Descriptor::open(staging_.last(), source, DELETE | FILE_WRITE_DATA | READ_CONTROL,
                                            false, FILE_SHARE_READ);
            if (!leaf || !detail::privateAccess(leaf.get(), work))
                throw detail::Error("io.replacement_source_type");
#else
            leaf = detail::openAt(staging_.last(), source, O_RDONLY, token, work);
#endif
            detail::Metadata opened{};
            detail::openedStat(leaf.get(), opened, token, work);
            if (!detail::sameRevision(named, opened) || !pinMatches(stagedIdentity, stagedBytes, opened))
                throw detail::Error("io.replacement_source_changed");

            verifyDirectories(token, work);
            detail::Metadata immediatelyBefore{};
            detail::namedStat(staging_.last(), source, immediatelyBefore, token, work);
            if (!privateRegular(immediatelyBefore) || !detail::sameRevision(opened, immediatelyBefore))
                throw detail::Error("io.replacement_source_changed");

            detail::checkCancelled(token);
            work.attempt();
            effect = Effect::Unknown;
#ifdef _WIN32
            replaceByHandle(leaf.get(), root_.last(), destination);
#else
            if (::renameat(staging_.last(), source.c_str(), root_.last(), destination.c_str()) != 0)
                throw detail::Error("io.replace_failed");
#endif

            verifyDestination(destination, opened, leaf.get(), token, work);
#ifdef _WIN32
            detail::checkCancelled(token);
            work.attempt();
            if (!FlushFileBuffers(leaf.get()))
                throw detail::Error("io.replacement_file_sync");
#else
            syncDirectory(staging_.last(), token, work);
            syncDirectory(root_.last(), token, work);
#endif
            verifyDirectories(token, work);
            verifyDestination(destination, opened, leaf.get(), token, work);

            if (!leaf.close())
                throw detail::Error("io.close_failed");

            detail::checkCancelled(token);
            return Result<Effect>::Success(Effect::Committed);
        } catch (const detail::Error& error) {
            return failed(error.what(), effect, leaf, token);
        } catch (const std::bad_alloc&) {
            return failed("io.memory_limit", effect, leaf, token);
        }
    }

private:
    PathProfile profile_;
    std::mutex mutex_;
    std::unique_ptr<Reservation> owner_;
    std::unique_ptr<Reservation> descriptors_;
    detail::Chain root_;
    detail::Chain staging_;
    std::string startupError_;

    static Failure failure(std::string code, Effect effect) {
        Failure result;
        result.code = std::move(code);
        result.effect = effect;
        return result;
    }

    static Result<Effect> failed(std::string code, Effect effect, detail::Descriptor& leaf, const Token& token) {
        if (!leaf.close())
            code += "+io.close_failed";
        if (token.is_cancelled())
            return Result<Effect>::Cancelled(failure(std::move(code), effect));

        return Result<Effect>::Failure(failure(std::move(code), effect));
    }

    void retire() noexcept {
        (void)staging_.close();
        (void)root_.close();
        descriptors_.reset();
        owner_.reset();
    }

    std::string leafName(const std::string& path) const {
        auto components = detail::components(path, false, profile_);
        if (components.size() != 1)
            throw detail::Error("io.replacement_leaf");

#ifdef _WIN32
        const auto& component = components.front();
        if (component.size() > 1020 || component.back() == '.' || component.back() == ' ' ||
            component.find_first_of(":*?\"<>|") != std::string::npos)
            throw detail::Error("io.invalid_path");
#endif
        return std::move(components.front());
    }

    void verifyDirectories(const Token& token, detail::Work& work) const {
        root_.verify(detail::volumeParent, token, work);
        staging_.verify(root_.last(), token, work);
        detail::Metadata opened{};
        detail::openedStat(staging_.last(), opened, token, work);
#ifdef _WIN32
        Reservation temporary(Reservation::Kind::Descriptors);
        work.attempt();
        auto directory = detail::Descriptor::open(root_.last(), staging_.directories.front().name, READ_CONTROL);
        if (!directory || !detail::privateAccess(directory.get(), work))
            throw detail::Error("io.replacement_staging_mode");
        detail::Metadata current{};
        detail::openedStat(directory.get(), current, token, work);
        if (!detail::sameObject(opened, current))
            throw detail::Error("io.directory_changed");
#else
        if ((opened.st_mode & 07777) != 0700 || opened.st_uid != ::geteuid())
            throw detail::Error("io.replacement_staging_mode");
#endif
    }

    static bool privateRegular(const detail::Metadata& value) {
#ifdef _WIN32
        return detail::isRegular(value) && value.st_nlink == 1;
#else
        return S_ISREG(value.st_mode) && (value.st_mode & 07777) == 0600 && value.st_nlink == 1;
#endif
    }

    static bool pinMatches(const Identity& expected, std::int64_t expectedBytes, const detail::Metadata& actual) {
        if (!privateRegular(actual) || actual.st_size != expectedBytes ||
                !std::cmp_equal(actual.st_nlink, expected.linkCount))
            return false;

        const auto objectId = std::to_string(actual.st_dev) + ":" + std::to_string(actual.st_ino);
        const auto revision = detail::revision(actual);
        return objectId == expected.objectId && revision == expected.revision;
    }

    void verifyDestination(const std::string& target, const detail::Metadata& before, detail::NativeHandle held,
                           const Token& token, detail::Work& work) const {
        detail::Metadata named{};
        detail::Metadata opened{};
        detail::namedStat(root_.last(), target, named, token, work);
        detail::openedStat(held, opened, token, work);
        // Rename can advance ctime. The held inode, size and mtime must still
        // match, and the name must resolve to the currently observed revision.
        if (!privateRegular(named) || !privateRegular(opened) || !detail::sameObject(before, opened) ||
                before.st_size != opened.st_size || !sameModification(before, opened) || !detail::sameRevision(named, opened))
            throw detail::Error("io.replacement_destination_changed");
    }

#ifdef _WIN32
    static bool sameModification(const detail::Metadata& before, const detail::Metadata& after)
    {
        return before.modified == after.modified;
    }

    static void replaceByHandle(HANDLE leaf, HANDLE directory, const std::string& destination)
    {
        alignas(FILE_RENAME_INFORMATION) std::array<unsigned char,
            sizeof(FILE_RENAME_INFORMATION) + 255 * sizeof(wchar_t)> storage{};
        auto* request = reinterpret_cast<FILE_RENAME_INFORMATION*>(storage.data());
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, destination.data(),
            static_cast<int>(destination.size()), request->FileName, 255);
        if (length <= 0)
            throw detail::Error("io.invalid_path");
        request->ReplaceIfExists = TRUE;
        request->RootDirectory = directory;
        request->FileNameLength = static_cast<ULONG>(length * sizeof(wchar_t));
        IO_STATUS_BLOCK status{};
        const auto size = static_cast<ULONG>(sizeof(FILE_RENAME_INFORMATION) + request->FileNameLength);
        if (NtSetInformationFile(leaf, &status, request, size, FileRenameInformation) < 0)
            throw detail::Error("io.replace_failed");
    }
#else
    static bool sameModification(const detail::Metadata& before, const detail::Metadata& after)
    {
        return detail::modified(before).tv_sec == detail::modified(after).tv_sec &&
               detail::modified(before).tv_nsec == detail::modified(after).tv_nsec;
    }

    static void syncDirectory(int directory, const Token& token, detail::Work& work) {
        for (;;) {
            detail::checkCancelled(token);
            work.attempt();
            const int status = ::fsync(directory);
            const int error = errno;
            detail::checkCancelled(token);
            if (status == 0)
                return;
            if (error != EINTR)
                throw detail::Error("io.replacement_directory_sync");
        }
    }
#endif
};

} // namespace pipelang::io
