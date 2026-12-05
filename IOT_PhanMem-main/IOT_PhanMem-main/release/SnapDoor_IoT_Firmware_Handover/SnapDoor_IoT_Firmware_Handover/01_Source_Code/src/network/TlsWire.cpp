#include "TlsWire.h"
#include <WiFi.h>
#include <mbedtls/x509.h>
#include "config.h"

namespace snapdoor {

HttpError TlsWire::open(const char* host, const char* rootCa, uint32_t timeoutMs) {
    client_.stop();
    if (WiFi.status() != WL_CONNECTED) return HttpError::WifiUnavailable;
    IPAddress address;
    if (!WiFi.hostByName(host, address)) return HttpError::DnsFailure;
    client_.setCACert(rootCa);
    const uint32_t effectiveTimeout = timeoutMs < 15000 ? 15000 : timeoutMs;
    client_.setHandshakeTimeout((effectiveTimeout + 999) / 1000);
    // Hostname is passed explicitly for SNI and certificate name verification.
    const uint32_t started = millis();
#ifdef SNAPDOOR_HW_TEST_PROFILE
    Serial.printf("TLS_OPEN host=%s ip=%s heap=%lu\n",
                  host, address.toString().c_str(),
                  static_cast<unsigned long>(ESP.getFreeHeap()));
#endif
    if (client_.connect(address, 443, host, rootCa, nullptr, nullptr)) {
        client_.setTimeout((cfg::HTTP_RESPONSE_TIMEOUT_MS + 999) / 1000);
        return HttpError::None;
    }
    char ignored[80]{}; // never log peer details/credentials here
    const int error = client_.lastError(ignored, sizeof(ignored));
#ifdef SNAPDOOR_HW_TEST_PROFILE
    Serial.printf("TLS_CONNECT_ERR=%d msg=%s\n", error, ignored);
#endif
    client_.stop();
    if (error == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) return HttpError::InvalidCertificate;
    if (uint32_t(millis() - started) >= effectiveTimeout) return HttpError::ConnectTimeout;
    return HttpError::TlsFailure;
}

size_t TlsWire::write(const uint8_t* bytes, size_t length) {
    return client_.write(bytes, length);
}

WireRead TlsWire::readByte(uint8_t& out, uint32_t timeoutMs) {
    const uint32_t started = millis();
    for (;;) {
        if (client_.available()) {
            const int value = client_.read();
            if (value >= 0) { out = static_cast<uint8_t>(value); return WireRead::Byte; }
        }
        if (!client_.connected()) return WireRead::Closed;
        if (uint32_t(millis() - started) >= timeoutMs) return WireRead::Timeout;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

} // namespace snapdoor
