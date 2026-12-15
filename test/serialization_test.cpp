#include <doctest.h>
#include "serialization.hpp"
#include "buildinfo.hpp"
#include "schema.hpp"

using namespace std;
using namespace nplex;
using namespace nplex::msgs;

namespace fb = flatbuffers;

TEST_CASE("create_ping_request")
{
    auto buf = create_ping_request(1024, "abcde");
    auto verifier = fb::Verifier(buf.data(), buf.size());
    auto msg = fb::GetRoot<Message>(buf.data());

    REQUIRE(verifier.VerifyBuffer<Message>(nullptr));
    CHECK(msg->content_type() == MsgContent::PING_REQUEST);

    auto req = msg->content_as_PING_REQUEST();
    REQUIRE(req != nullptr);

    CHECK(req->cid() == 1024);
    CHECK(req->payload()->str() == "abcde");
}

TEST_CASE("create_login_request")
{
    auto buf = create_login_request(1024, "user", "password");
    auto verifier = fb::Verifier(buf.data(), buf.size());
    auto msg = fb::GetRoot<Message>(buf.data());

    REQUIRE(verifier.VerifyBuffer<Message>(nullptr));
    CHECK(msg->content_type() == MsgContent::LOGIN_REQUEST);

    auto req = msg->content_as_LOGIN_REQUEST();
    REQUIRE(req != nullptr);

    CHECK(req->cid() == 1024);
    CHECK(req->schema() == SCHEMA3_HASH);
    CHECK(req->username()->str() == "user");
    CHECK(req->password()->str() == "password");
}

TEST_CASE("create_snapshot_request")
{
    auto buf = create_snapshot_request(1024, 10042);
    auto verifier = fb::Verifier(buf.data(), buf.size());
    auto msg = fb::GetRoot<Message>(buf.data());

    REQUIRE(verifier.VerifyBuffer<Message>(nullptr));
    CHECK(msg->content_type() == MsgContent::SNAPSHOT_REQUEST);

    auto req = msg->content_as_SNAPSHOT_REQUEST();
    REQUIRE(req != nullptr);

    CHECK(req->cid() == 1024);
    CHECK(req->rev() == 10042);
}

TEST_CASE("create_updates_request")
{
    auto buf = create_updates_request(1024, 10042);
    auto verifier = fb::Verifier(buf.data(), buf.size());
    auto msg = fb::GetRoot<Message>(buf.data());

    REQUIRE(verifier.VerifyBuffer<Message>(nullptr));
    CHECK(msg->content_type() == MsgContent::UPDATES_REQUEST);

    auto req = msg->content_as_UPDATES_REQUEST(); 
    REQUIRE(req != nullptr);

    CHECK(req->cid() == 1024);
    CHECK(req->rev() == 10042);
}

TEST_CASE("create_updates_ack")
{
    auto buf = create_updates_ack(10042);
    auto verifier = fb::Verifier(buf.data(), buf.size());
    auto msg = fb::GetRoot<Message>(buf.data());

    REQUIRE(verifier.VerifyBuffer<Message>(nullptr));
    CHECK(msg->content_type() == MsgContent::UPDATES_ACK);

    auto resp = msg->content_as_UPDATES_ACK(); 
    REQUIRE(resp != nullptr);

    CHECK(resp->urev() == 10042);
}
