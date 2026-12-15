#include <doctest.h>
#include "connection_impl.hpp"
#include "serialization.hpp"

using namespace std;
using namespace nplex;
using namespace nplex::msgs;

namespace {

    uv_buf_t create_network_msg(const outgoing_network_frame_t *msg)
    {
        uv_buf_t ret = uv_buf_init(nullptr, 0);

        ret.base = new char[msg->length()];
        ret.len = msg->length();

        char *ptr = ret.base;
        memcpy(ptr, &msg->len, sizeof(msg->len));
        ptr += sizeof(msg->len);
        memcpy(ptr, &msg->checksum, sizeof(msg->checksum));
        ptr += sizeof(msg->checksum);
        memcpy(ptr, msg->content.data(), msg->content.size());
        ptr += msg->content.size();

        return ret;
    }

} // unnamed namespace

TEST_CASE("output_msg")
{
    outgoing_network_frame_t msg(create_login_request(1024, "jdoe", "password"));
    uv_buf_t network_msg = create_network_msg(&msg);
    auto parsed_msg = parse_network_frame(network_msg.base, network_msg.len);

    REQUIRE(parsed_msg != nullptr);
    CHECK(parsed_msg->content_type() == MsgContent::LOGIN_REQUEST);
    CHECK(parsed_msg->content_as_LOGIN_REQUEST()->cid() == 1024);
    CHECK(parsed_msg->content_as_LOGIN_REQUEST()->username()->str() == "jdoe");
    CHECK(parsed_msg->content_as_LOGIN_REQUEST()->password()->str() == "password");

    delete[] network_msg.base;
}
