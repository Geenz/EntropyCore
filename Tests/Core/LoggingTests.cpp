#include <Logging/ConsoleSink.h>
#include <Logging/FileSink.h>
#include <Logging/Logger.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <format>
#include <future>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace
{
using namespace EntropyEngine::Core::Logging;
using namespace std::chrono_literals;

class PausedOutput : public std::stringbuf
{
public:
    std::promise<std::thread::id> writer;
    std::promise<void> release;

protected:
    std::streamsize xsputn(const char* data, std::streamsize count) override {
        pauseWriter();
        return std::stringbuf::xsputn(data, count);
    }

    int_type overflow(int_type value) override {
        pauseWriter();
        return std::stringbuf::overflow(value);
    }

private:
    void pauseWriter() {
        std::call_once(_firstWrite, [this] {
            auto resume = release.get_future();
            writer.set_value(std::this_thread::get_id());
            resume.wait();
        });
    }

    std::once_flag _firstWrite;
};

class TemporaryLog
{
public:
    TemporaryLog() {
        static std::atomic<unsigned> serial{0};
        path = std::filesystem::temp_directory_path() /
               std::format("entropy-logger-{}-{}.log", std::chrono::steady_clock::now().time_since_epoch().count(),
                           serial.fetch_add(1));
    }

    ~TemporaryLog() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }

    std::vector<std::string> lines() const {
        std::ifstream stream(path);
        std::vector<std::string> records;
        for (std::string line; std::getline(stream, line);) {
            records.push_back(std::move(line));
        }

        return records;
    }

    std::filesystem::path path;
};

TEST(Logging, PausedConsoleLetsProducerFinishAndFlushWaitsForAcceptedRecords) {
    Logger logger("blocked-output");
    logger.addSink(std::make_shared<ConsoleSink>(false, false));

    PausedOutput output;
    auto writer = output.writer.get_future();
    auto* previousBuffer = std::cout.rdbuf(&output);
    auto producer = std::async(std::launch::async, [&logger] {
        std::string category = "caller-owned-category";
        logger.log(LogLevel::Info, category, std::string("first record"));
        logger.log(LogLevel::Info, category, std::string("second record"));
        category.assign(category.size(), 'x');
        return std::this_thread::get_id();
    });

    const auto writerEntered = writer.wait_for(5s);
    const auto producerFinished = producer.wait_for(2s);
    std::promise<void> flushStarted;
    auto flushing = flushStarted.get_future();
    auto flush = std::async(std::launch::async, [&logger, &flushStarted] {
        flushStarted.set_value();
        logger.flush();
    });
    flushing.wait();
    const auto flushWhilePaused = flush.wait_for(30ms);
    output.release.set_value();
    const auto producerId = producer.get();
    flush.get();
    std::cout.rdbuf(previousBuffer);

    ASSERT_EQ(writerEntered, std::future_status::ready);
    EXPECT_NE(writer.get(), producerId);
    EXPECT_EQ(producerFinished, std::future_status::ready);
    EXPECT_EQ(flushWhilePaused, std::future_status::timeout);
    const auto text = output.str();
    const auto first = text.find("[caller-owned-category] first record");
    const auto second = text.find("[caller-owned-category] second record");
    EXPECT_NE(first, std::string::npos);
    EXPECT_NE(second, std::string::npos);
    EXPECT_LT(first, second);
}

TEST(Logging, ConcurrentProducersReachBothFilesInOrderAndDrainAtDestruction) {
    TemporaryLog firstFile;
    TemporaryLog secondFile;
    auto firstSink = std::make_shared<FileSink>(firstFile.path.string(), false);
    auto secondSink = std::make_shared<FileSink>(secondFile.path.string(), false);
    constexpr int producerCount = 4;
    constexpr int recordsPerProducer = 80;
    {
        Logger logger("ordered-outputs");
        logger.addSink(firstSink);
        logger.addSink(secondSink);
        std::vector<std::thread> producers;
        for (int producer = 0; producer < producerCount; ++producer) {
            producers.emplace_back([producer, &logger] {
                for (int record = 0; record < recordsPerProducer; ++record) {
                    logger.log(LogLevel::Info, "race", std::format("producer={} record={}", producer, record));
                }
            });
        }

        for (auto& producer : producers) {
            producer.join();
        }
    }

    const auto records = firstFile.lines();
    ASSERT_EQ(records, secondFile.lines());
    ASSERT_EQ(records.size(), producerCount * recordsPerProducer);
    for (int producer = 0; producer < producerCount; ++producer) {
        const auto label = std::format("[race] producer={} record=", producer);
        int expected = 0;
        for (const auto& line : records) {
            const auto position = line.find(label);
            if (position != std::string::npos) {
                EXPECT_EQ(std::stoi(line.substr(position + label.size())), expected);
                ++expected;
            }
        }

        EXPECT_EQ(expected, recordsPerProducer);
    }
}

TEST(Logging, SinkLevelChangesOnlyAffectNewRecordsAndFatalDrainsOutput) {
    TemporaryLog file;
    Logger logger("accepted-records");
    auto fileSink = std::make_shared<FileSink>(file.path.string(), false);
    logger.addSink(std::make_shared<ConsoleSink>(false, false));
    logger.addSink(fileSink);

    PausedOutput console;
    auto entered = console.writer.get_future();
    auto* previousBuffer = std::cout.rdbuf(&console);
    auto* previousErrorBuffer = std::cerr.rdbuf(&console);
    auto producer = std::async(std::launch::async, [&] {
        logger.log(LogLevel::Info, "filter", std::string("accepted before level change"));
        fileSink->setMinLevel(LogLevel::Error);
        logger.log(LogLevel::Info, "filter", std::string("filtered after level change"));
        logger.log(LogLevel::Error, "filter", std::string("ordinary error"));
    });
    const auto writerEntered = entered.wait_for(5s);
    const auto producerFinished = producer.wait_for(2s);
    std::promise<void> started;
    auto starting = started.get_future();
    auto fatal = std::async(std::launch::async, [&] {
        started.set_value();
        logger.log(LogLevel::Fatal, "filter", std::string("fatal record"));
    });
    starting.wait();
    const auto fatalWhilePaused = fatal.wait_for(30ms);
    console.release.set_value();
    producer.get();
    fatal.get();
    std::cout.rdbuf(previousBuffer);
    std::cerr.rdbuf(previousErrorBuffer);

    EXPECT_EQ(writerEntered, std::future_status::ready);
    EXPECT_EQ(producerFinished, std::future_status::ready);
    EXPECT_EQ(fatalWhilePaused, std::future_status::timeout);
    const auto records = file.lines();
    ASSERT_EQ(records.size(), 3u);
    EXPECT_NE(records[0].find("accepted before level change"), std::string::npos);
    EXPECT_NE(records[1].find("ordinary error"), std::string::npos);
    EXPECT_NE(records[2].find("fatal record"), std::string::npos);
}

TEST(Logging, QueuedOutputHonorsVirtualWriteAfterSinkTypeErasure) {
    class RecordingConsole : public ConsoleSink {
    public:
        void write(const LogEntry& entry) override {
            messages.push_back(entry.message);
        }

        std::vector<std::string> messages;
    };

    Logger logger("virtual-output");
    auto recording = std::make_shared<RecordingConsole>();
    LogSinkPtr sink = recording;
    logger.addSink(sink);
    logger.log(LogLevel::Info, "derived", std::string("first record"));
    logger.removeSink(sink);
    logger.log(LogLevel::Info, "derived", std::string("record after removal"));
    EXPECT_EQ(recording->messages, std::vector<std::string>{"first record"});
}
}
