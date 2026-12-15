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

nplex::outgoing_network_frame_t::outgoing_network_frame_t(DetachedBuffer &&msg) : content(std::move(msg))
{
    len = static_cast<std::uint32_t>(content.size());
    len = htonl(len);

    checksum = crc32(reinterpret_cast<const char *>(content.data()), content.size());
    checksum = htonl(checksum);

    buf[0] = uv_buf_t{.base = reinterpret_cast<char *>(&len), .len = 2 * sizeof(std::uint32_t)};
    buf[1] = uv_buf_t{.base = reinterpret_cast<char *>(content.data()), .len = content.size()};
}

const nplex::msgs::Message * nplex::parse_network_frame(const char *ptr, std::size_t len)
{
    if (len <= 2 * sizeof(std::uint32_t))
        return nullptr;

    std::uint32_t content_len = ntohl_ptr(ptr);

    if (len != (2 * sizeof(std::uint32_t) + content_len))
        return nullptr;

    std::uint32_t checksum = ntohl_ptr(ptr + sizeof(std::uint32_t));

    ptr += 2 * sizeof(std::uint32_t);
    len -= 2 * sizeof(std::uint32_t);

    if (checksum != crc32(ptr, len))
        return nullptr;

    auto verifier = flatbuffers::Verifier(reinterpret_cast<const std::uint8_t *>(ptr), len);

    if (!verifier.VerifyBuffer<Message>(nullptr))
        return nullptr;

    return flatbuffers::GetRoot<Message>(ptr);
}

flatbuffers::DetachedBuffer nplex::create_ping_request(std::size_t cid, const std::string &payload)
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

flatbuffers::DetachedBuffer nplex::create_login_request(std::size_t cid, const std::string &user, const std::string &password)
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

flatbuffers::DetachedBuffer nplex::create_snapshot_request(std::size_t cid, rev_t rev)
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

flatbuffers::DetachedBuffer nplex::create_updates_request(std::size_t cid, rev_t rev)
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

flatbuffers::DetachedBuffer nplex::create_submit_request(std::size_t cid, rev_t urev, bool force, const tx_impl_ptr &tx)
{
    FlatBufferBuilder builder;
    std::vector<Offset<KeyValue>> upserts;
    std::vector<Offset<String>> deletes;
    std::vector<Offset<String>> depends;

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
                            (const std::uint8_t *)std::get<stored_value_ptr>(item.second)->data(), 
                            std::get<stored_value_ptr>(item.second)->size()
                        )
                    )
                );
                break;

            default:
                break;
        }
    }

    for (const auto &item : tx->depends())
    {
        depends.push_back(builder.CreateString(item));
    }

    auto msg = CreateMessage(builder, 
        MsgContent::SUBMIT_REQUEST, 
        CreateSubmitRequest(builder, 
            cid,
            (tx->isolation() == transaction::isolation_e::SERIALIZABLE ? tx->rev_creation() : urev),
            tx->type(),
            builder.CreateVector(upserts),
            builder.CreateVector(deletes),
            builder.CreateVector(depends),
            force
        ).Union()
    );

    builder.Finish(msg);
    return builder.Release();
}

flatbuffers::DetachedBuffer nplex::create_sessions_request(std::size_t cid, bool stream)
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

flatbuffers::DetachedBuffer nplex::create_updates_ack(rev_t urev)
{
    FlatBufferBuilder builder;

    auto msg = CreateMessage(builder,
        MsgContent::UPDATES_ACK,
        CreateUpdatesAck(builder,
            urev
        ).Union()
    );

    builder.Finish(msg);
    return builder.Release();
}
