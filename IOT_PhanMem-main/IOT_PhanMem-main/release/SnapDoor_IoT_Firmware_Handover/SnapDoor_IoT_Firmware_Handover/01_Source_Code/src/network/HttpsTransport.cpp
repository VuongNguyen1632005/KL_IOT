#include "HttpsTransport.h"
#include "config.h"
#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

namespace snapdoor {

static bool equalIgnoreCase(const char* a, const char* b) {
    while (*a && *b) {
        if (tolower(static_cast<unsigned char>(*a++)) !=
            tolower(static_cast<unsigned char>(*b++))) return false;
    }
    return *a == 0 && *b == 0;
}

uint32_t HttpsTransport::remaining(uint32_t startedMs) const {
    const uint32_t used = uint32_t(wire_.nowMs() - startedMs);
    return used >= cfg::HTTP_TOTAL_TIMEOUT_MS ? 0 : cfg::HTTP_TOTAL_TIMEOUT_MS - used;
}

HttpError HttpsTransport::writeAll(const uint8_t* bytes, size_t length, uint32_t startedMs) {
    size_t sent = 0;
    while (sent < length) {
        if (!remaining(startedMs)) return HttpError::WriteTimeout;
        const size_t n = wire_.write(bytes + sent, length - sent);
        if (!n || n > length - sent) return HttpError::PartialWrite;
        sent += n;
    }
    return HttpError::None;
}

HttpError HttpsTransport::readOne(uint8_t& byte, uint32_t startedMs) {
    const uint32_t wait = remaining(startedMs);
    if (!wait) return HttpError::ReadTimeout;
    const WireRead result = wire_.readByte(byte, wait);
    if (result == WireRead::Byte) return HttpError::None;
    return result == WireRead::Timeout ? HttpError::ReadTimeout : HttpError::Interrupted;
}

HttpError HttpsTransport::readLine(char* out, size_t capacity, uint32_t startedMs) {
    size_t n = 0;
    for (;;) {
        uint8_t c = 0;
        const HttpError e = readOne(c, startedMs);
        if (e != HttpError::None) return e;
        if (c == '\n') {
            if (n && out[n-1] == '\r') --n;
            out[n] = 0;
            return HttpError::None;
        }
        if (!c || n + 1 >= capacity) return HttpError::InvalidResponse;
        out[n++] = static_cast<char>(c);
    }
}

static bool parseLength(const char* text, size_t& length) {
    if (!*text) return false;
    length = 0;
    for (const char* p=text; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
        if (length > cfg::HTTP_MAX_RESPONSE_BYTES / 10) return false;
        length = length * 10 + static_cast<size_t>(*p - '0');
        if (length > cfg::HTTP_MAX_RESPONSE_BYTES) return false;
    }
    return true;
}

HttpResult HttpsTransport::request(const HttpRequest& req, char* response, size_t capacity,
                                   bool wifiConnected, bool timeValid) {
    HttpResult result;
    if (!response || !capacity) { result.error = HttpError::ResponseTooLarge; return result; }
    response[0] = 0;
    if (!wifiConnected) { result.error = HttpError::WifiUnavailable; return result; }
    if (!timeValid) { result.error = HttpError::TimeInvalid; return result; }
    if (!validHost(req.host) || !validPath(req.path) || !validToken(req.bearer_token) ||
        (req.method == HttpMethod::Get && req.body_length) ||
        (req.body_length && !req.body) ||
        req.body_length > cfg::CAMERA_MAX_JPEG_BYTES ||
        (req.body_length && req.body_type == BodyType::None)) {
        result.error = HttpError::InvalidEndpoint; return result;
    }
    if (!req.root_ca || !strstr(req.root_ca, "-----BEGIN CERTIFICATE-----") ||
        !strstr(req.root_ca, "-----END CERTIFICATE-----")) {
        result.error = HttpError::MissingTrustAnchor; return result;
    }
    const uint32_t start = wire_.nowMs();
    struct CloseGuard { IHttpWire& wire; ~CloseGuard() { wire.close(); } } guard{wire_};
    result.error = wire_.open(req.host, req.root_ca, cfg::HTTP_CONNECT_TIMEOUT_MS);
    if (result.error != HttpError::None) return result;
    const char* method = req.method == HttpMethod::Get ? "GET" : req.method == HttpMethod::Post ? "POST" : "PUT";
    const char* content = req.body_type == BodyType::Json ? "application/json" :
                          req.body_type == BodyType::Jpeg ? "image/jpeg" : nullptr;
    char header[1200];
    const int n = snprintf(header, sizeof(header),
        "%s %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Bearer %s\r\n"
        "Connection: close\r\nContent-Length: %lu\r\n%s%s%s\r\n",
        method, req.path, req.host, req.bearer_token,
        static_cast<unsigned long>(req.body_length),
        content ? "Content-Type: " : "", content ? content : "", content ? "\r\n" : "");
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(header)) {
        result.error = HttpError::InvalidEndpoint; return result;
    }
    result.error = writeAll(reinterpret_cast<const uint8_t*>(header), static_cast<size_t>(n), start);
    if (result.error != HttpError::None) return result;
    if (req.body_length) {
        result.error = writeAll(req.body, req.body_length, start);
        if (result.error != HttpError::None) return result;
    }
    char line[513];
    result.error = readLine(line, sizeof(line), start);
    if (result.error != HttpError::None) return result;
    if ((strncmp(line, "HTTP/1.1 ", 9) && strncmp(line, "HTTP/1.0 ", 9)) ||
        strlen(line) < 12 || line[9] < '1' || line[9] > '5' ||
        line[10] < '0' || line[10] > '9' || line[11] < '0' || line[11] > '9') {
        result.error = HttpError::InvalidResponse; return result;
    }
    result.status = (line[9]-'0')*100 + (line[10]-'0')*10 + (line[11]-'0');
    bool hasLength = false, chunked = false;
    size_t contentLength = 0, headerBytes = 0;
    for (unsigned count=0; count<64; ++count) {
        result.error = readLine(line, sizeof(line), start);
        if (result.error != HttpError::None) return result;
        if (!line[0]) break;
        headerBytes += strlen(line);
        if (headerBytes > cfg::HTTP_MAX_HEADER_BYTES || count == 63) {
            result.error = HttpError::InvalidResponse; return result;
        }
        char* colon = strchr(line, ':');
        if (!colon) { result.error = HttpError::InvalidResponse; return result; }
        *colon++ = 0;
        while (*colon == ' ' || *colon == '\t') ++colon;
        if (equalIgnoreCase(line, "Content-Length")) {
            size_t parsed = 0;
            if (!parseLength(colon, parsed) || (hasLength && parsed != contentLength)) {
                result.error = HttpError::ResponseTooLarge; return result;
            }
            contentLength = parsed; hasLength = true;
        } else if (equalIgnoreCase(line, "Transfer-Encoding")) {
            if (!equalIgnoreCase(colon, "chunked")) {
                result.error = HttpError::InvalidResponse; return result;
            }
            chunked = true;
        } else if (equalIgnoreCase(line, "Retry-After")) {
            result.retry_after_sec = parseRetryAfterSeconds(colon);
        }
    }
    if (chunked && hasLength) { result.error = HttpError::InvalidResponse; return result; }
    const size_t limit = capacity - 1 < cfg::HTTP_MAX_RESPONSE_BYTES ? capacity - 1 : cfg::HTTP_MAX_RESPONSE_BYTES;
    if (hasLength && contentLength > limit) { result.error = HttpError::ResponseTooLarge; return result; }
    size_t wanted = hasLength ? contentLength : 0;
    if (chunked) {
        for (;;) {
            result.error = readLine(line, sizeof(line), start);
            if (result.error != HttpError::None) return result;
            size_t chunk = 0; bool any = false;
            for (const char* p=line; *p && *p != ';'; ++p) {
                const char c = *p;
                const int digit = c >= '0' && c <= '9' ? c-'0' :
                    c >= 'a' && c <= 'f' ? c-'a'+10 : c >= 'A' && c <= 'F' ? c-'A'+10 : -1;
                if (digit < 0 || chunk > cfg::HTTP_MAX_RESPONSE_BYTES / 16) {
                    result.error = HttpError::InvalidResponse; return result;
                }
                chunk = chunk*16 + digit; any = true;
            }
            if (!any) { result.error = HttpError::InvalidResponse; return result; }
            if (chunk > limit - result.response_length) { result.error = HttpError::ResponseTooLarge; return result; }
            if (chunk == 0) {
                result.error = readLine(line, sizeof(line), start); // only empty trailer supported
                if (result.error != HttpError::None || line[0]) result.error = HttpError::InvalidResponse;
                break;
            }
            wanted = chunk;
            while (wanted--) {
                uint8_t b=0; result.error = readOne(b, start);
                if (result.error != HttpError::None) return result;
                response[result.response_length++] = static_cast<char>(b);
            }
            uint8_t cr=0, lf=0;
            result.error = readOne(cr, start);
            if (result.error != HttpError::None) return result;
            result.error = readOne(lf, start);
            if (result.error != HttpError::None) return result;
            if (cr != '\r' || lf != '\n') { result.error = HttpError::InvalidResponse; return result; }
        }
    } else if (hasLength) {
        while (wanted--) {
            uint8_t b=0; result.error = readOne(b, start);
            if (result.error != HttpError::None) return result;
            response[result.response_length++] = static_cast<char>(b);
        }
    } else if (result.status != 204 && result.status != 304) {
        for (;;) {
            uint8_t b=0;
            const uint32_t wait = remaining(start);
            if (!wait) { result.error = HttpError::ReadTimeout; return result; }
            const WireRead rd = wire_.readByte(b, wait);
            if (rd == WireRead::Closed) break;
            if (rd == WireRead::Timeout) { result.error = HttpError::ReadTimeout; return result; }
            if (result.response_length == limit) { result.error = HttpError::ResponseTooLarge; return result; }
            response[result.response_length++] = static_cast<char>(b);
        }
    }
    response[result.response_length] = 0;
    if (req.expect_json && result.status >= 200 && result.status < 300 && result.response_length) {
        JsonDocument doc;
        if (deserializeJson(doc, response, result.response_length) || !doc.is<JsonObject>()) {
            result.error = HttpError::InvalidResponse; return result;
        }
    }
    result.error = classifyStatus(result.status);
    return result;
}

} // namespace snapdoor
