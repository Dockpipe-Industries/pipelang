// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "DocumentWriter.hpp"

#include <pipelang/model/byte_buffer.hpp>
#include <pipelang/model/cancellation.hpp>
#include <pipelang/model/result.hpp>

#include <cstdint>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace pipelang::json {

template<class Contract, class Node>
class DocumentWriteOperations : public Contract {
protected:
    template<class T> using Result = pipelang::model::Result<T, std::string>;
    using Token = pipelang::model::CancellationToken;

public:
    Result<void> BeginObject() override {
        return invoke<void>([&] { writer().beginObject(); });
    }

    Result<void> BeginArray() override {
        return invoke<void>([&] { writer().beginArray(); });
    }

    Result<void> Name(std::string key) override {
        return invoke<void>([&] { writer().name(key); });
    }

    Result<void> EndObject() override {
        return invoke<void>([&] { writer().endObject(); });
    }

    Result<void> EndArray() override {
        return invoke<void>([&] { writer().endArray(); });
    }

    Result<void> WriteText(std::string value) override {
        return invoke<void>([&] { writer().text(value); });
    }

    Result<void> WriteInteger(std::int64_t value) override {
        return invoke<void>([&] { writer().integer(value); });
    }

    Result<void> WriteFinite(double value) override {
        return invoke<void>([&] { writer().finite(value); });
    }

    Result<void> WriteBoolean(bool value) override {
        return invoke<void>([&] { writer().boolean(value); });
    }

    Result<void> WriteNull() override {
        return invoke<void>([&] { writer().nullValue(); });
    }

    Result<void> WriteValue(Node value, Token token) override {
        return invoke<void>([&] {
            writer().borrowed({value.document, value.node}, [&] { return token.is_cancelled(); });
        });
    }

protected:
    virtual DocumentWriter& writer() = 0;

    template<class T, class Operation>
    static Result<T> invoke(Operation&& operation) {
        try {
            if constexpr (std::is_void_v<T>) {
                std::forward<Operation>(operation)();
                return Result<void>::Success();
            } else {
                return Result<T>::Success(std::forward<Operation>(operation)());
            }
        } catch (const ReadFailure& error) {
            if (std::string_view(error.what()) == "json.cancelled")
                return Result<T>::Cancelled(error.what());

            return Result<T>::Failure(error.what());
        } catch (const std::bad_alloc&) {
            return Result<T>::Failure("json.memory_limit");
        }
    }
};

template<class Contract, class Node>
class DocumentWriterAdapter final : public DocumentWriteOperations<Contract, Node> {
    using Base = DocumentWriteOperations<Contract, Node>;

public:
    DocumentWriterAdapter(Reader& reader, RenderOptions options, JsonByteSink sink)
        : owned_(std::in_place, reader, options, std::move(sink)), writer_(*owned_) {}

    explicit DocumentWriterAdapter(DocumentWriter& writer) : writer_(writer) {}

    pipelang::model::Result<std::int64_t, std::string> Finish() override {
        return Base::template invoke<std::int64_t>([&] {
            return static_cast<std::int64_t>(writer_.finish());
        });
    }

private:
    DocumentWriter& writer() override { return writer_; }

    std::optional<DocumentWriter> owned_;
    DocumentWriter& writer_;
};

template<class Contract, class Node>
class DocumentValueOutputAdapter final : public DocumentWriteOperations<Contract, Node> {
    using Base = DocumentWriteOperations<Contract, Node>;
    using Buffer = pipelang::model::ByteBuffer;
    using Token = pipelang::model::CancellationToken;

public:
    DocumentValueOutputAdapter(Reader& reader, std::size_t maximumBytes)
        : value_(reader, maximumBytes) {
        if (maximumBytes > pipelang::model::maximumByteBufferBytes)
            throw ReadFailure("json.writer.options");
    }

    pipelang::model::Result<Buffer, std::string> Finish(Token token) override {
        return Base::template invoke<Buffer>([&] {
            return Buffer(value_.finish([&] { return token.is_cancelled(); }));
        });
    }

private:
    DocumentWriter& writer() override { return value_.writer(); }

    DocumentValueWriter value_;
};

} // namespace pipelang::json
