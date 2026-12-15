#include "connection_impl.hpp"
#include "nplex-cpp/exception.hpp"
#include "client_impl.hpp"
#include "utils.hpp"
#include <fmt/format.h>
#include <arpa/inet.h>
#include <cassert>

// ==========================================================
// Internal (static) functions
// ==========================================================

template <typename T>
static auto get_handle(T* obj) -> decltype(reinterpret_cast<std::conditional_t<std::is_const<T>::value, const uv_handle_t*, uv_handle_t*>>(obj)) {
    return reinterpret_cast<std::conditional_t<std::is_const<T>::value, const uv_handle_t*, uv_handle_t*>>(obj);
}

template <typename T>
static auto get_stream(T* obj) -> decltype(reinterpret_cast<std::conditional_t<std::is_const<T>::value, const uv_stream_t*, uv_stream_t*>>(obj)) {
    return reinterpret_cast<std::conditional_t<std::is_const<T>::value, const uv_stream_t*, uv_stream_t*>>(obj);
}

/**
 * Convert an string address to a sockaddr.
 * 
 * This is a blocking function (eventual DNS call).
 * 
 * @param[in] loop Event loop.
 * @param[in] addr Address to convert.
 * 
 * @return The sockaddr.
 * 
 * @exception nplex_exception If the address is invalid. 
 */
static struct sockaddr_storage get_sockaddr(uv_loop_t *loop, const nplex::addr_t &addr)
{
    using namespace nplex;

    int rc = 0;
    sockaddr_storage ret;

    std::memset(&ret, 0, sizeof(ret));

    switch (addr.family())
    {
        case AF_INET:
            if ((rc = uv_ip4_addr(addr.host().c_str(), addr.port(), reinterpret_cast<sockaddr_in *>(&ret))) != 0)
                throw nplex_exception(uv_strerror(rc));
            break;

        case AF_INET6:
            if ((rc = uv_ip6_addr(addr.host().c_str(), addr.port(), reinterpret_cast<sockaddr_in6 *>(&ret))) != 0)
                throw nplex_exception(uv_strerror(rc));
            break;

        case AF_UNSPEC:
        {
            uv_getaddrinfo_t req;
            struct addrinfo hints;

            std::memset(&req, 0, sizeof(req));
            std::memset(&hints, 0, sizeof(hints));

            hints.ai_socktype = SOCK_STREAM;
            hints.ai_protocol = IPPROTO_TCP;

            // Request address info made synchronously (at this point no other tasks are done)
            std::string port = std::to_string(addr.port());
            if ((rc = uv_getaddrinfo(loop, &req, nullptr, addr.host().c_str(), port.c_str(), &hints)) != 0) {
                if (req.addrinfo) uv_freeaddrinfo(req.addrinfo);
                throw nplex_exception(uv_strerror(rc));
            }

            if (req.addrinfo->ai_family != AF_INET && req.addrinfo->ai_family != AF_INET6) {
                uv_freeaddrinfo(req.addrinfo);
                throw nplex_exception(fmt::format("invalid address family: {}", addr.str()));
            }

            memmove(&ret, req.addrinfo->ai_addr, req.addrinfo->ai_addrlen);
            uv_freeaddrinfo(req.addrinfo);
            break;
        }

        default:
            throw nplex_exception(fmt::format("unrecognized address family: {}", addr.str()));
    }

    return ret;
}

static void cb_tcp_alloc(uv_handle_t *handle, std::size_t suggested_size, uv_buf_t *buf)
{
    UNUSED(suggested_size);

    auto obj = reinterpret_cast<nplex::connection_impl *>(handle->data);

    buf->base = obj->m_input_buffer;
    buf->len = sizeof(obj->m_input_buffer);
}

static void cb_tcp_read(uv_stream_t *stream, ssize_t nread, const uv_buf_t *buf)
{
    using namespace nplex;

    auto obj = reinterpret_cast<nplex::connection_impl *>(stream->data);

    if (nread == 0)
        return;

    if (nread == UV_EOF || buf->base == nullptr) {
        obj->disconnect(ERR_CLOSED_BY_PEER);
        return;
    }

    if (nread < 0) {
        obj->disconnect(static_cast<int>(nread));
        return;
    }

    obj->m_input_msg.append(buf->base, static_cast<std::size_t>(nread));

    while (obj->m_input_msg.size() >= 2 * sizeof(outgoing_network_frame_t::len))
    {
        const char *ptr = obj->m_input_msg.data();
        std::uint32_t content_len = ntohl_ptr(ptr);
        std::size_t frame_len = content_len + 2 * sizeof(std::uint32_t);

        if (obj->m_input_msg.size() < frame_len)
            break;

        auto msg = parse_network_frame(ptr, frame_len);

        if (!msg) {
            obj->disconnect(ERR_MSG_ERROR);
            return;
        }

        obj->m_stats.recv_msgs++;
        obj->m_stats.recv_bytes += frame_len;
        obj->client()->on_msg_received(obj, msg);

        obj->m_input_msg.erase(0, frame_len);
    }
}

static void cb_tcp_connect(uv_connect_t *req, int status)
{
    auto obj = reinterpret_cast<nplex::connection_impl *>(req->handle->data);

    delete req;

    if (status < 0) {
        obj->disconnect(status);
        return;
    }

    obj->m_state = nplex::connection_impl::state_e::CONNECTED;
    uv_read_start(get_stream(&obj->m_tcp), ::cb_tcp_alloc, ::cb_tcp_read);

    obj->client()->on_connection_established(obj);
}

static void cb_tcp_close(uv_handle_t *handle)
{
    auto *obj = reinterpret_cast<nplex::connection_impl *>(handle->data);

    obj->m_state = nplex::connection_impl::state_e::CLOSED;
    obj->client()->on_connection_closed(obj);
}

static void cb_tcp_write(uv_write_t *req, int status)
{
    using namespace nplex;

    auto msg = std::unique_ptr<outgoing_network_frame_t>(reinterpret_cast<outgoing_network_frame_t *>(req));
    auto obj = reinterpret_cast<connection_impl *>(req->handle->data);

    assert(msg);
    assert(obj->m_stats.unack_msgs > 0);
    assert(obj->m_stats.unack_bytes >= msg->length());

    obj->m_stats.unack_msgs--;
    obj->m_stats.unack_bytes -= msg->length();
    obj->m_stats.sent_msgs++;
    obj->m_stats.sent_bytes += msg->length();

    if (status < 0) {
        obj->disconnect(status);
        return;
    }

    auto ptr = flatbuffers::GetRoot<msgs::Message>(msg->content.data());
    assert(ptr);

    obj->client()->on_msg_delivered(obj, ptr);
}

// ==========================================================
// nplex functions
// ==========================================================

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

    if (!verifier.VerifyBuffer<msgs::Message>(nullptr))
        return nullptr;

    return flatbuffers::GetRoot<msgs::Message>(ptr);
}

// ==========================================================
// outgoing_network_frame_t methods
// ==========================================================

nplex::outgoing_network_frame_t::outgoing_network_frame_t(flatbuffers::DetachedBuffer &&msg) : content(std::move(msg))
{
    len = static_cast<std::uint32_t>(content.size());
    len = htonl(len);

    checksum = crc32(reinterpret_cast<const char *>(content.data()), content.size());
    checksum = htonl(checksum);

    buf[0] = uv_buf_t{.base = reinterpret_cast<char *>(&len), .len = 2 * sizeof(std::uint32_t)};
    buf[1] = uv_buf_t{.base = reinterpret_cast<char *>(content.data()), .len = content.size()};
}

// ==========================================================
// connection_impl methods
// ==========================================================

nplex::connection_impl::connection_impl(const addr_t &addr, uv_loop_t *loop, const connection_params_t &params) : m_addr(addr)
{
    if (m_addr.port() == 0)
        throw nplex_exception("Invalid address: {}", m_addr.str());

    m_params.max_unack_msgs = (params.max_unack_msgs == 0 ? UINT32_MAX : params.max_unack_msgs);
    m_params.max_unack_bytes = (params.max_unack_bytes == 0 ? UINT32_MAX : params.max_unack_bytes);

    m_tcp.loop = loop;
    m_tcp.data = this;
}

nplex::connection_impl::~connection_impl()
{
    assert(this->connection_impl::is_closed());
}

void nplex::connection_impl::connect()
{
    int rc = 0;

    if (!is_closed())
        throw nplex_exception("trying to connect a non-closed connection");

    assert(is_closed());

    m_state = state_e::CONNECTING;
    m_input_msg.clear();
    m_stats = {};
    m_error = 0;

    if ((rc = uv_tcp_init(m_tcp.loop, &m_tcp)) != 0)
        throw nplex_exception(uv_strerror(rc));

    if ((rc = uv_tcp_nodelay(&m_tcp, 1)) != 0) // disable nagle
        throw nplex_exception(uv_strerror(rc));

    m_tcp.data = this;

    struct sockaddr_storage addr_in = ::get_sockaddr(m_tcp.loop, m_addr);
    uv_connect_t* connect = new uv_connect_t();

    if ((rc = uv_tcp_connect(connect, &m_tcp, reinterpret_cast<struct sockaddr *>(&addr_in), ::cb_tcp_connect)) != 0) {
        delete connect;
        throw nplex_exception(uv_strerror(rc));
    }
}

void nplex::connection_impl::disconnect(int rc)
{
    if (is_closed())
        return;

    if (!m_error)
        m_error = rc;

    if (!uv_is_closing(get_handle(&m_tcp)))
        uv_close(get_handle(&m_tcp), ::cb_tcp_close);
}

void nplex::connection_impl::send(flatbuffers::DetachedBuffer &&buf)
{
    int rc = 0;

    if (m_state != state_e::CONNECTED)
        throw nplex_exception("connection is not established");

    auto msg = new outgoing_network_frame_t(std::move(buf));
    auto len = msg->length();

    if (m_stats.unack_msgs >= m_params.max_unack_msgs) {
        disconnect(ERR_QUEUE_EXCEEDED);
        return;
    }

    if (m_stats.unack_bytes + len >= m_params.max_unack_bytes) {
        disconnect(ERR_QUEUE_EXCEEDED);
        return;
    }

    if ((rc = uv_write(&msg->req, get_stream(&m_tcp), msg->buf.data(), static_cast<unsigned int>(msg->buf.size()), ::cb_tcp_write)) != 0) {
        delete msg;
        disconnect(rc);
        return;
    }

    m_stats.unack_msgs++;
    m_stats.unack_bytes += len;
}
