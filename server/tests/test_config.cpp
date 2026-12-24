#include <gtest/gtest.h>

#include "mss/config/config.hpp"

TEST(ConfigTest, DefaultsAreValidForIpad8) {
    const char* argv[] = {"mss_server"};
    const auto res = mss::parse_cli_args(1, argv);
    ASSERT_TRUE(res.config.has_value());
    EXPECT_EQ(res.config->bind_address, "0.0.0.0");
    EXPECT_EQ(res.config->control_port, 48200);
    EXPECT_EQ(res.config->video_port, 48201);
    EXPECT_EQ(res.config->width, 1620);
    EXPECT_EQ(res.config->height, 1215);
    EXPECT_EQ(res.config->fps, 60);
    EXPECT_EQ(res.config->bitrate_kbps, 8000u);
    EXPECT_FALSE(res.config->show_help);
}

TEST(ConfigTest, ParsesCustomArguments) {
    const char* argv[] = {
        "mss_server",
        "--bind", "127.0.0.1",
        "--port", "49000",
        "--video-port", "49001",
        "--width", "1280",
        "--height", "960",
        "--fps", "30",
        "--bitrate", "6000",
        "--name", "CachyPC",
        "--debug",
    };
    const auto res = mss::parse_cli_args(18, argv);
    ASSERT_TRUE(res.config.has_value());
    EXPECT_EQ(res.config->bind_address, "127.0.0.1");
    EXPECT_EQ(res.config->control_port, 49000);
    EXPECT_EQ(res.config->video_port, 49001);
    EXPECT_EQ(res.config->width, 1280);
    EXPECT_EQ(res.config->height, 960);
    EXPECT_EQ(res.config->fps, 30);
    EXPECT_EQ(res.config->bitrate_kbps, 6000u);
    EXPECT_EQ(res.config->server_name, "CachyPC");
    EXPECT_EQ(res.config->log_level, mss::LogLevel::Debug);
}

TEST(ConfigTest, RejectsInvalidPortAndUnknownFlags) {
    const char* bad_port[] = {"mss_server", "--port", "0"};
    EXPECT_FALSE(mss::parse_cli_args(3, bad_port).config.has_value());

    const char* unknown[] = {"mss_server", "--nope"};
    EXPECT_FALSE(mss::parse_cli_args(2, unknown).config.has_value());
}
