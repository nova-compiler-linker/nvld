#include "../Test.h"
#include "nvld/cache/Certificate.h"
using namespace nvld;
void run() {
  // A certificate can contain more small records than an ordinary request.
  Json::Array rows(1000010, Json(false));
  cache::Certificate certificate{Json(std::move(rows))};
  auto ordinary = encodeFrame("NVRCERT1", certificate.payload);
  CHECK(!ordinary && ordinary.error().category == FailureClass::Resource);
  auto encoded = cache::encodeCertificate(certificate);
  CHECK(encoded && encoded.value().size() < cache::certificateCodecLimits().maxBytes);
  auto decoded = decodeFrame(Bytes(encoded.value()), "NVRCERT1", cache::certificateCodecLimits());
  CHECK(decoded && decoded.value().array().size() == 1000010);
  // The larger envelope does not relax the certificate's actual schema.
  auto invalid = cache::decodeCertificate(Bytes(encoded.value()));
  CHECK(!invalid && invalid.error().category == FailureClass::Input);
  auto limit = cache::certificateCodecLimits();
  limit.maxBytes = 1024;
  CHECK(!encodeFrame("NVRCERT1", certificate.payload, limit));
}
TEST_MAIN(run())
