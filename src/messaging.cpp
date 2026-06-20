#include "nplex-cpp/exception.hpp"
#include "messaging.hpp"
#include "transaction_impl.hpp"
#include "buildinfo.hpp"
#include "utils.hpp"
#include "utf8.h"
#include <cassert>

using namespace nplex::msgs;
using namespace flatbuffers;

// ==========================================================
// nplex functions
// ==========================================================

nplex::output_msg_t::output_msg_t(DetachedBuffer &&msg) : content(std::move(msg))
{
    len = static_cast<std::uint32_t>(content.size() + 4 * sizeof(std::uint32_t));
    len = htonl(len);

    metadata = htonl(0); // not-compressed

    checksum = crc32(reinterpret_cast<const char *>(&len), sizeof(len));
    checksum = crc32(reinterpret_cast<const char *>(&metadata), sizeof(metadata), checksum);
    checksum = crc32(reinterpret_cast<const char *>(content.data()), content.size(), checksum);
    checksum = htonl(checksum);

    delimiter = htonl(0xFFFFFFFF);

    buf[0] = uv_buf_t{.base = reinterpret_cast<char *>(&len), .len = sizeof(uint32_t)};
    buf[1] = uv_buf_t{.base = reinterpret_cast<char *>(&metadata), .len = sizeof(uint32_t)};
    buf[2] = uv_buf_t{.base = reinterpret_cast<char *>(content.data()), .len = content.size()};
    buf[3] = uv_buf_t{.base = reinterpret_cast<char *>(&checksum), .len = sizeof(uint32_t)};
    buf[4] = uv_buf_t{.base = reinterpret_cast<char *>(&delimiter), .len = sizeof(uint32_t)};
}

const nplex::msgs::Message * nplex::parse_network_msg(const char *ptr, size_t len)
{
    if (len <= 4 * sizeof(std::uint32_t) || len % sizeof(std::uint64_t) != 0)
        return nullptr;

    if (len != ntohl_ptr(ptr))
        return nullptr;

    std::uint32_t metadata = ntohl_ptr(ptr + sizeof(std::uint32_t));
    UNUSED(metadata);

    std::uint32_t checksum = ntohl_ptr(ptr + len - 2 * sizeof(std::uint32_t));

    if (checksum != crc32(ptr, len - 2 * sizeof(std::uint32_t)))
        return nullptr;

    ptr += 2 * sizeof(std::uint32_t);
    len -= 4 * sizeof(std::uint32_t);

    auto verifier = flatbuffers::Verifier(reinterpret_cast<const std::uint8_t *>(ptr), len);

    if (!verifier.VerifyBuffer<Message>(nullptr))
        return nullptr;

    return flatbuffers::GetRoot<Message>(ptr);
}

flatbuffers::DetachedBuffer nplex::create_ping_msg(std::size_t cid, const std::string &payload)
{
    FlatBufferBuilder builder;

    auto msg = CreateMessage(builder, 
        MsgContent::PING_REQUEST, 
        CreatePingRequest(builder, 
            cid, 
            builder.CreateString(payload)
        ).Union()
    );

    builder.Finish(msg);
    return builder.Release();
}

flatbuffers::DetachedBuffer nplex::create_login_msg(std::size_t cid, const std::string &user, const std::string &password)
{
    FlatBufferBuilder builder;

    auto msg = CreateMessage(builder, 
        MsgContent::LOGIN_REQUEST, 
        CreateLoginRequest(builder, 
            cid, 
            SCHEMA3_HASH,
            builder.CreateString(user), 
            builder.CreateString(password)
        ).Union()
    );

    builder.Finish(msg);
    return builder.Release();
}

flatbuffers::DetachedBuffer nplex::create_snapshot_msg(std::size_t cid, rev_t rev)
{
    FlatBufferBuilder builder;

    auto msg = CreateMessage(builder, 
        MsgContent::SNAPSHOT_REQUEST,
        CreateSnapshotRequest(builder, 
            cid, 
            rev
        ).Union()
    );

    builder.Finish(msg);
    return builder.Release();
}

flatbuffers::DetachedBuffer nplex::create_updates_msg(std::size_t cid, rev_t rev)
{
    FlatBufferBuilder builder;

    auto msg = CreateMessage(builder, 
        MsgContent::UPDATES_REQUEST,
        CreateUpdatesRequest(builder, 
            cid, 
            rev
        ).Union()
    );

    builder.Finish(msg);
    return builder.Release();
}

flatbuffers::DetachedBuffer nplex::create_submit_msg(std::size_t cid, rev_t crev, bool force, const tx_impl_ptr &tx)
{
    FlatBufferBuilder builder;
    std::vector<Offset<KeyValue>> upserts;
    std::vector<Offset<String>> deletes;
    std::vector<Offset<String>> ensures;

    for (const auto &item : tx->items())
    {
        switch (std::get<transaction_impl::action_e>(item.second))
        {
            case transaction_impl::action_e::DELETE:
                deletes.push_back(builder.CreateString(item.first.data(), item.first.size()));
                break;

            case transaction_impl::action_e::UPSERT:
                upserts.push_back(
                    CreateKeyValue(
                        builder, 
                        builder.CreateString(item.first.data(), item.first.size()), 
                        builder.CreateVector(
                            (const std::uint8_t *)std::get<value_ptr>(item.second)->data().c_str(), 
                            std::get<value_ptr>(item.second)->data().size()
                        )
                    )
                );
                break;

            default:
                break;
        }
    }

    for (const auto &item : tx->ensures())
    {
        ensures.push_back(builder.CreateString(item));
    }

    auto msg = CreateMessage(builder, 
        MsgContent::SUBMIT_REQUEST, 
        CreateSubmitRequest(builder, 
            cid,
            (tx->isolation() == transaction::isolation_e::SERIALIZABLE ? tx->rev_creation() : crev),
            tx->type(),
            builder.CreateVector(upserts),
            builder.CreateVector(deletes),
            builder.CreateVector(ensures),
            force
        ).Union()
    );

    builder.Finish(msg);
    return builder.Release();
}

flatbuffers::DetachedBuffer nplex::create_sessions_msg(std::size_t cid, bool stream)
{
    FlatBufferBuilder builder;

    auto msg = CreateMessage(builder,
        MsgContent::SESSIONS_REQUEST,
        CreateSessionsRequest(builder,
            cid,
            stream
        ).Union()
    );

    builder.Finish(msg);
    return builder.Release();
}
