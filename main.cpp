#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr char kDatabasePath[] = "storage.db";
constexpr std::uint64_t kBucketCount = 262144;
constexpr std::uint64_t kMagic = 0x30353142444b5646ULL;
constexpr std::int64_t kNullOffset = -1;

#pragma pack(push, 1)
struct Header {
    std::uint64_t magic;
    std::uint64_t bucket_count;
};

struct Record {
    std::int64_t next;
    std::uint64_t hash;
    std::int32_t value;
    std::uint8_t key_length;
    std::uint8_t active;
    char key[64];
};
#pragma pack(pop)

static_assert(sizeof(Record) == 86);

class Database {
public:
    Database() {
        file_ = std::fopen(kDatabasePath, "r+b");
        if (file_ == nullptr) {
            file_ = std::fopen(kDatabasePath, "w+b");
            initialize();
        } else {
            validate();
        }
    }

    ~Database() {
        if (file_ != nullptr) {
            std::fflush(file_);
            std::fclose(file_);
        }
    }

    void insert(const std::string &key, std::int32_t value) {
        const std::uint64_t hash = hash_key(key);
        const std::uint64_t bucket = hash % kBucketCount;
        std::int64_t current = read_bucket(bucket);
        while (current != kNullOffset) {
            Record record = read_record(current);
            if (record.active != 0 && record.value == value && record.hash == hash && key_equals(record, key)) {
                return;
            }
            current = record.next;
        }

        Record record{};
        record.next = read_bucket(bucket);
        record.hash = hash;
        record.value = value;
        record.key_length = static_cast<std::uint8_t>(key.size());
        record.active = 1;
        std::memcpy(record.key, key.data(), key.size());

        const std::int64_t offset = append_record(record);
        write_bucket(bucket, offset);
    }

    void erase(const std::string &key, std::int32_t value) {
        const std::uint64_t hash = hash_key(key);
        const std::uint64_t bucket = hash % kBucketCount;
        std::int64_t current = read_bucket(bucket);
        while (current != kNullOffset) {
            Record record = read_record(current);
            if (record.active != 0 && record.value == value && record.hash == hash && key_equals(record, key)) {
                record.active = 0;
                write_record(current, record);
                return;
            }
            current = record.next;
        }
    }

    void find(const std::string &key) {
        const std::uint64_t hash = hash_key(key);
        const std::uint64_t bucket = hash % kBucketCount;
        std::int64_t current = read_bucket(bucket);
        std::vector<std::int32_t> values;
        while (current != kNullOffset) {
            Record record = read_record(current);
            if (record.active != 0 && record.hash == hash && key_equals(record, key)) {
                values.push_back(record.value);
            }
            current = record.next;
        }
        if (values.empty()) {
            std::cout << "null\n";
            return;
        }
        std::sort(values.begin(), values.end());
        for (std::size_t index = 0; index < values.size(); ++index) {
            if (index != 0) {
                std::cout << ' ';
            }
            std::cout << values[index];
        }
        std::cout << '\n';
    }

private:
    FILE *file_ = nullptr;

    static std::uint64_t hash_key(const std::string &key) {
        std::uint64_t hash = 1469598103934665603ULL;
        for (unsigned char ch : key) {
            hash ^= ch;
            hash *= 1099511628211ULL;
        }
        return hash;
    }

    static bool key_equals(const Record &record, const std::string &key) {
        return record.key_length == key.size() && std::memcmp(record.key, key.data(), key.size()) == 0;
    }

    static std::int64_t bucket_offset(std::uint64_t bucket) {
        return static_cast<std::int64_t>(sizeof(Header) + bucket * sizeof(std::int64_t));
    }

    void initialize() {
        Header header{kMagic, kBucketCount};
        write_bytes(0, &header, sizeof(header));
        std::array<std::int64_t, 1024> empty_block{};
        empty_block.fill(kNullOffset);
        std::int64_t offset = static_cast<std::int64_t>(sizeof(Header));
        for (std::uint64_t written = 0; written < kBucketCount; written += empty_block.size()) {
            write_bytes(offset, empty_block.data(), sizeof(empty_block));
            offset += static_cast<std::int64_t>(sizeof(empty_block));
        }
        std::fflush(file_);
    }

    void validate() {
        Header header{};
        read_bytes(0, &header, sizeof(header));
        if (header.magic != kMagic || header.bucket_count != kBucketCount) {
            std::fclose(file_);
            std::remove(kDatabasePath);
            file_ = std::fopen(kDatabasePath, "w+b");
            initialize();
        }
    }

    std::int64_t read_bucket(std::uint64_t bucket) {
        std::int64_t head = kNullOffset;
        read_bytes(bucket_offset(bucket), &head, sizeof(head));
        return head;
    }

    void write_bucket(std::uint64_t bucket, std::int64_t offset) {
        write_bytes(bucket_offset(bucket), &offset, sizeof(offset));
    }

    Record read_record(std::int64_t offset) {
        Record record{};
        read_bytes(offset, &record, sizeof(record));
        return record;
    }

    void write_record(std::int64_t offset, const Record &record) {
        write_bytes(offset, &record, sizeof(record));
    }

    std::int64_t append_record(const Record &record) {
        std::fseek(file_, 0, SEEK_END);
        const std::int64_t offset = static_cast<std::int64_t>(std::ftell(file_));
        if (std::fwrite(&record, sizeof(record), 1, file_) != 1) {
            std::perror("fwrite");
            std::exit(1);
        }
        std::fflush(file_);
        return offset;
    }

    void read_bytes(std::int64_t offset, void *buffer, std::size_t size) {
        std::fseek(file_, static_cast<long>(offset), SEEK_SET);
        if (std::fread(buffer, size, 1, file_) != 1) {
            std::perror("fread");
            std::exit(1);
        }
    }

    void write_bytes(std::int64_t offset, const void *buffer, std::size_t size) {
        std::fseek(file_, static_cast<long>(offset), SEEK_SET);
        if (std::fwrite(buffer, size, 1, file_) != 1) {
            std::perror("fwrite");
            std::exit(1);
        }
    }
};

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    Database database;

    int query_count = 0;
    std::cin >> query_count;
    for (int query_index = 0; query_index < query_count; ++query_index) {
        std::string command;
        std::string key;
        std::cin >> command >> key;
        if (command[0] == 'f') {
            database.find(key);
        } else {
            std::int32_t value = 0;
            std::cin >> value;
            if (command[0] == 'i') {
                database.insert(key, value);
            } else {
                database.erase(key, value);
            }
        }
    }

    return 0;
}
