#include "../../DsscProcessor/DsscProcessor.hh"

#include <chrono>
#include <gtest/gtest.h>
#include <cstdlib>
#include <memory>
#include <thread>
#include <unistd.h>
#include <utility>

#include "karabo/core/DeviceClient.hh"
#include "karabo/core/DeviceServer.hh"
#include "karabo/data/types/Hash.hh"
#include "karabo/net/EventLoop.hh"
#include "karabo/util/PluginLoader.hh"


#define DEVICE_SERVER_ID "testDeviceSrvCpp"
#define TEST_DEVICE_ID   "testDsscProcessor"
#define LOG_PRIORITY     "DEBUG"  // Can also be "FATAL", "INFO" or "ERROR"

#define DEV_CLI_TIMEOUT_SEC 2
#define STATE_TIMEOUT_SEC   10


/**
 * @brief Test fixture for the DsscProcessor device class.
 */
class DsscProcessorFixture: public testing::Test {
protected:

    DsscProcessorFixture() = default;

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
        karabo::data::Hash config("serverId", DEVICE_SERVER_ID, "log.level", LOG_PRIORITY);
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
            m_deviceCli->instantiate(DEVICE_SERVER_ID, "DsscProcessor",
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


TEST_F(DsscProcessorFixture, testDeviceInstantiation){
    using namespace karabo::data;

    instantiateTestDevice(Hash("deviceId", TEST_DEVICE_ID));

    // The initialization function moves the device to OFF.
    const State state = waitWhileState(State::INIT);
    EXPECT_EQ(state, State::OFF) << "Unexpected state: " << state.name();

    deinstantiateTestDevice();
}
