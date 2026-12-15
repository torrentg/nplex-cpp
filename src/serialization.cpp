#include "nplex-cpp/exception.hpp"
#include "serialization.hpp"
#include "transaction_impl.hpp"
#include "buildinfo.hpp"
#include "utils.hpp"
#include <cassert>

using namespace nplex::msgs;
using namespace flatbuffers;

// ==========================================================
// nplex functions
// ==========================================================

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
