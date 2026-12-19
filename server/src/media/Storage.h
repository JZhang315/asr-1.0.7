#pragma once
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace vc::media {

struct StorageConfig {
    std::string type = "s3"; // s3 | filesystem
    // s3 (SeaweedFS S3 gateway or any S3-compatible store)
    std::string endpoint = "http://127.0.0.1:8333", bucket = "vc-photos", region = "us-east-1", accessKey, secretKey, caFile;
    // filesystem (local disk or mounted NAS)
    std::string path = "data/photos";
    int timeoutSec = 10;
};

struct StorageError : std::runtime_error { using std::runtime_error::runtime_error; };

// Thread-safe: every call uses its own connection.
class Storage {
public:
    virtual ~Storage() = default;
    virtual std::string type() const = 0;
    virtual void init() = 0; // create bucket/directory if missing
    virtual void put(const std::string& key, const std::string& data, const std::string& contentType) = 0;
    virtual std::optional<std::string> get(const std::string& key) = 0;
    virtual void remove(const std::string& key) = 0; // idempotent
    virtual bool health() = 0;
};

std::unique_ptr<Storage> makeStorage(const StorageConfig& cfg);

} // namespace vc::media
