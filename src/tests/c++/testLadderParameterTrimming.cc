/*
 * Author: xctrl
 *
 * Created on January 30, 2023, 04:21 PM
 *
 * Copyright (c) European XFEL GmbH Hamburg. All rights reserved.
 */

#include "../../LadderParameterTrimming/DsscLadderParameterTrimming.hh"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <memory>
#include <gtest/gtest.h>
#include <sstream>
#include <thread>
#include <unistd.h>
#include <utility>

#include "karabo/core/DeviceClient.hh"
#include "karabo/core/DeviceServer.hh"
#include "karabo/net/EventLoop.hh"
#include "karabo/data/types/Hash.hh"
#include "karabo/util/PluginLoader.hh"


#define DEVICE_SERVER_ID "testDeviceSrvCpp"
#define TEST_DEVICE_ID   "testDsscLadderParameterTrimming"
#define LOG_PRIORITY     "DEBUG"  // Can also be "FATAL", "INFO" or "ERROR"

#define DEV_CLI_TIMEOUT_SEC 2
#define STATE_TIMEOUT_SEC   10


/**
 * @brief Test fixture for the DsscDevices device class.
 */
class LadderTrimmingFixture: public testing::Test {
protected:

    LadderTrimmingFixture() = default;

    void SetUp( ) {
        // Use a private broker topic, so that the test can never reach
        // devices (or hardware) running on the shared lab broker.
        const std::string topic = "DSSC_TEST_" + std::to_string(::getpid());
        ::setenv("KARABO_BROKER_TOPIC", topic.c_str(), 1);

        m_eventLoopThread = std::thread(&karabo::net::EventLoop::work);

        // Load the library dynamically
        const karabo::data::Hash& pluginConfig = karabo::data::Hash("pluginDirectory", ".");
        karabo::util::PluginLoader::create("PluginLoader", pluginConfig)->update();

        // Instantiate C++ Device Server.
        karabo::data::Hash config("serverId", DEVICE_SERVER_ID,"log.level", LOG_PRIORITY);
        m_deviceSrv = karabo::core::DeviceServer::create("DeviceServer", config);
        m_deviceSrv->finalizeInternalInitialization();
        // Instantiate Device Client.
        m_deviceCli = std::make_shared<karabo::core::DeviceClient>();
    }

    void TearDown( ) {
        m_deviceCli.reset();
        m_deviceSrv.reset();
        karabo::net::EventLoop::stop();
        m_eventLoopThread.join();
    }

    void instantiateTestDevice(const karabo::data::Hash& devConfig) {

        std::pair<bool, std::string> success =
            m_deviceCli->instantiate(DEVICE_SERVER_ID, "DsscLadderParameterTrimming",
                                     devConfig, DEV_CLI_TIMEOUT_SEC);

        ASSERT_TRUE(success.first)
            << "Error instantiating '" << TEST_DEVICE_ID << "':\n"
            << success.second;
    }

    void deinstantiateTestDevice() {
        ASSERT_NO_THROW(
            m_deviceCli->killDevice(TEST_DEVICE_ID, DEV_CLI_TIMEOUT_SEC))
        << "Failed to deinstantiate device '" << TEST_DEVICE_ID << "'";
    }

    // Poll the device state until it leaves `transient`, or the timeout expires.
    karabo::data::State waitWhileState(const karabo::data::State& transient) {
        using karabo::data::State;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(STATE_TIMEOUT_SEC);
        State state = m_deviceCli->get<State>(TEST_DEVICE_ID, "state");
        while (state == transient && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            state = m_deviceCli->get<State>(TEST_DEVICE_ID, "state");
        }
        return state;
    }

    std::thread m_eventLoopThread;

    karabo::core::DeviceServer::Pointer m_deviceSrv;
    karabo::core::DeviceClient::Pointer m_deviceCli;
};


/**
 * Copy the default full config file shipped with the device sources, and the
 * files it lists, into a fresh temporary directory. The device rewrites these
 * files during initialization, so it must not be pointed at the sources.
 *
 * @return the path of the copied full config file
 */
static std::string copyDefaultFullConfig() {
    namespace fs = std::filesystem;
    // __FILE__ is <src>/tests/c++/<this file>
    const fs::path srcConfigDir = fs::path(__FILE__).parent_path().parent_path().parent_path() / "ConfigFiles";

    const fs::path tmpDir = fs::temp_directory_path() / ("dssc_trimming_test_" + std::to_string(::getpid()));
    fs::remove_all(tmpDir);
    fs::create_directories(tmpDir);

    const std::string confName = "F2Init.conf";
    fs::copy_file(srcConfigDir / confName, tmpDir / confName);

    // Lines starting with "---" are section titles, the others name the files.
    std::ifstream conf(srcConfigDir / confName);
    std::string line;
    while (std::getline(conf, line)) {
        if (line.empty() || line.rfind("---", 0) == 0) continue;
        fs::copy_file(srcConfigDir / line, tmpDir / line);
    }
    return (tmpDir / confName).string();
}


TEST_F(LadderTrimmingFixture, testDeviceInstantiation){
    using karabo::data::Hash;
    using karabo::data::State;

    const std::string fullConfigFileName = copyDefaultFullConfig();

    auto hash = Hash(
        "deviceId", TEST_DEVICE_ID,
        "environment", "FENICE",
        "quadrantId", "FENICE",
        "pptDeviceServerId", DEVICE_SERVER_ID,
        "recvDeviceServerId", DEVICE_SERVER_ID,
        "recvDeviceUDPPort", 8080,
        "dataSource", "XFELDAQSystem",
        "sendingASICs", "11110000_11110000",
        "fullConfigFileName", fullConfigFileName);
    instantiateTestDevice(hash);

    // The initialization function goes through STARTING and loads the full
    // config file. Without PPT, receiver and processor devices around, it
    // then ends in ERROR.
    State state = waitWhileState(State::INIT);
    state = waitWhileState(State::STARTING);
    EXPECT_EQ(state, State::ERROR) << "Unexpected state: " << state.name();
    EXPECT_EQ(m_deviceCli->get<std::string>(TEST_DEVICE_ID, "status"), "Not all devices are available");

    deinstantiateTestDevice();

    std::filesystem::remove_all(std::filesystem::path(fullConfigFileName).parent_path());
}
