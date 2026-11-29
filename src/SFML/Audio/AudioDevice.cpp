////////////////////////////////////////////////////////////
//
// SFML - Simple and Fast Multimedia Library
// Copyright (C) 2007-2026 Laurent Gomila (laurent@sfml-dev.org)
//
// This software is provided 'as-is', without any express or implied warranty.
// In no event will the authors be held liable for any damages arising from the use of this software.
//
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it freely,
// subject to the following restrictions:
//
// 1. The origin of this software must not be misrepresented;
//    you must not claim that you wrote the original software.
//    If you use this software in a product, an acknowledgment
//    in the product documentation would be appreciated but is not required.
//
// 2. Altered source versions must be plainly marked as such,
//    and must not be misrepresented as being the original software.
//
// 3. This notice may not be removed or altered from any source distribution.
//
////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////
// Headers
////////////////////////////////////////////////////////////
#include <SFML/Audio/AudioDevice.hpp>
#include <SFML/Audio/PlaybackDevice.hpp>

#include <SFML/System/Err.hpp>

#include <algorithm>
#include <array>
#include <ostream>
#include <unordered_map>

#include <cassert>


namespace sf::priv
{
namespace
{
// Instead of a variable in an anonymous namespace,
// we use a function that returns a reference to a static
// variable to delay initialization of the variable as long
// as possible, i.e. until it is requested by someone.
// This also avoids static initialization order races in the
// event some other static object gets/sets the current device.
struct CurrentDeviceSelection
{
    std::optional<std::string> selection;
    bool                       useNull{};
};

CurrentDeviceSelection& getCurrentDeviceSelection()
{
    static CurrentDeviceSelection currentDeviceSelection;
    return currentDeviceSelection;
}

// The same applies here
struct NotificationCallback
{
    std::mutex                           mutex;
    PlaybackDevice::NotificationCallback callback;
};

NotificationCallback& getNotificationCallback()
{
    static NotificationCallback notificationCallback;
    return notificationCallback;
}
} // namespace


////////////////////////////////////////////////////////////
AudioDevice::AudioDevice()
{
    // Ensure we only ever have a single AudioDevice instance
    assert(getInstance() == nullptr);
    getInstance() = this;

    // Create the log
    m_log.emplace();

    if (const auto result = ma_log_init(nullptr, &*m_log); result != MA_SUCCESS)
    {
        m_log.reset();
        err() << "Failed to initialize the audio log: " << ma_result_description(result) << std::endl;
        return;
    }

    // Register our logging callback to output any warning/error messages
    if (const auto result = ma_log_register_callback(&*m_log,
                                                     ma_log_callback_init(
                                                         [](void*, std::uint32_t level, const char* message)
                                                         {
                                                             if (level <= MA_LOG_LEVEL_WARNING)
                                                                 err() << "miniaudio " << ma_log_level_to_string(level)
                                                                       << ": " << message << std::flush;
                                                         },
                                                         nullptr));
        result != MA_SUCCESS)
        err() << "Failed to register audio log callback: " << ma_result_description(result) << std::endl;

    if (!initialize())
        err() << "Failed to initialize audio context, device or engine" << std::endl;
}


////////////////////////////////////////////////////////////
AudioDevice::~AudioDevice()
{
    // Destroy the engine
    if (m_engine)
        ma_engine_uninit(&*m_engine);

    // Destroy the playback device
    if (m_playbackDevice)
        ma_device_uninit(&*m_playbackDevice);

    // Destroy the context
    if (m_context)
        ma_context_uninit(&*m_context);

    // Destroy the log
    if (m_log)
        ma_log_uninit(&*m_log);

    // Ensure we only ever have a single AudioDevice instance
    assert(getInstance() != nullptr);
    getInstance() = nullptr;
}


////////////////////////////////////////////////////////////
ma_engine* AudioDevice::getEngine()
{
    auto* instance = getInstance();

    if (instance && instance->m_engine)
        return &*instance->m_engine;

    return nullptr;
}


////////////////////////////////////////////////////////////
bool AudioDevice::reinitialize()
{
    auto* instance = getInstance();

    // We don't have to do anything if an instance doesn't exist yet
    if (!instance)
        return true;

    const std::lock_guard lock(instance->m_resourcesMutex);

    // Deinitialize all audio resources
    for (const auto& entry : instance->m_resources)
        entry.deinitializeFunc(entry.resource);

    // Destroy the old engine
    if (instance->m_engine)
        ma_engine_uninit(&*instance->m_engine);

    // Destroy the old playback device
    if (instance->m_playbackDevice)
        ma_device_uninit(&*instance->m_playbackDevice);

    // Destroy the old context
    if (instance->m_context)
        ma_context_uninit(&*instance->m_context);

    // Create the new objects
    const auto result = instance->initialize();

    // Reinitialize all audio resources
    for (const auto& entry : instance->m_resources)
        entry.reinitializeFunc(entry.resource);

    return result;
}


////////////////////////////////////////////////////////////
std::vector<AudioDevice::DeviceEntry> AudioDevice::getAvailableDevices()
{
    const auto getDevices = [](auto& context)
    {
        ma_device_info* deviceInfos{};
        std::uint32_t   deviceCount{};

        // Get the playback devices
        if (const auto result = ma_context_get_devices(&context, &deviceInfos, &deviceCount, nullptr, nullptr);
            result != MA_SUCCESS)
        {
            err() << "Failed to get audio playback devices: " << ma_result_description(result) << std::endl;
            return std::vector<DeviceEntry>{};
        }

        std::vector<DeviceEntry> deviceList;
        deviceList.reserve(deviceCount);

        // In order to report devices with identical names and still allow
        // the user to differentiate between them when selecting, we append
        // an index (number) to their name starting from the second entry
        std::unordered_map<std::string, int> deviceIndices;
        deviceIndices.reserve(deviceCount);

        for (auto i = 0u; i < deviceCount; ++i)
        {
            auto  name  = std::string(deviceInfos[i].name);
            auto& index = deviceIndices[name];

            ++index;

            if (index > 1)
                name += ' ' + std::to_string(index);

            // Make sure the default device is always placed at the front
            deviceList.emplace(deviceInfos[i].isDefault ? deviceList.begin() : deviceList.end(),
                               DeviceEntry{name, deviceInfos[i].id, deviceInfos[i].isDefault == MA_TRUE});
        }

        return deviceList;
    };

    std::vector<DeviceEntry> deviceList;
    auto                     retry       = false;
    const ma_backend         nullBackend = ma_backend_null;
    const ma_backend*        retryBackend{};

    // Use an existing instance's context if one exists
    if (auto* instance = getInstance(); instance && instance->m_context)
    {
        deviceList = getDevices(*instance->m_context);

        if (deviceList.empty() && (instance->m_context->backend != ma_backend_null))
        {
            // Retry with null backend
            retry        = true;
            retryBackend = &nullBackend;
        }
        else if (instance->m_context->backend == ma_backend_null)
        {
            // Retry with default backend
            retry        = true;
            retryBackend = nullptr;
        }
    }
    else
    {
        // Otherwise, construct a temporary context
        ma_context context{};

        if (const auto result = ma_context_init(nullptr, 0, nullptr, &context); result != MA_SUCCESS)
        {
            err() << "Failed to initialize the audio playback context: " << ma_result_description(result) << std::endl;
            return {};
        }

        deviceList = getDevices(context);

        if (deviceList.empty() && (context.backend != ma_backend_null))
        {
            // Retry with null backend
            retry        = true;
            retryBackend = &nullBackend;
        }

        ma_context_uninit(&context);
    }

    if (retry)
    {
        // Construct a temporary context using the selected backend to retry
        ma_context context{};

        if (const auto result = ma_context_init(retryBackend, 1, nullptr, &context); result != MA_SUCCESS)
        {
            err() << "Failed to initialize the audio playback context: " << ma_result_description(result) << std::endl;
            return {};
        }

        auto retryDeviceList = getDevices(context);

        if (!retryDeviceList.empty())
            deviceList = std::move(retryDeviceList);

        ma_context_uninit(&context);
    }

    return deviceList;
}


////////////////////////////////////////////////////////////
bool AudioDevice::setDevice(const std::string& name)
{
    auto& selection     = getCurrentDeviceSelection();
    selection.useNull   = false;
    selection.selection = name;
    return reinitialize();
}


////////////////////////////////////////////////////////////
bool AudioDevice::setDeviceToDefault()
{
    auto& selection   = getCurrentDeviceSelection();
    selection.useNull = false;
    selection.selection.reset();
    return reinitialize();
}


////////////////////////////////////////////////////////////
bool AudioDevice::setDeviceToNull()
{
    auto& selection   = getCurrentDeviceSelection();
    selection.useNull = true;
    return reinitialize();
}


////////////////////////////////////////////////////////////
std::optional<std::string> AudioDevice::getDevice()
{
    auto* instance = getInstance();

    if (!instance || !instance->m_playbackDevice)
        return std::nullopt;

    std::array<char, MA_MAX_DEVICE_NAME_LENGTH + 1> deviceName{};
    std::size_t                                     deviceNameLength{};

    if (const auto result = ma_device_get_name(&*instance->m_playbackDevice,
                                               ma_device_type_playback,
                                               deviceName.data(),
                                               deviceName.size(),
                                               &deviceNameLength);
        result != MA_SUCCESS)
    {
        err() << "Failed to get the name of audio playback device: " << ma_result_description(result) << std::endl;
        return std::nullopt;
    }

    return std::string(deviceName.data(), deviceNameLength);
}


////////////////////////////////////////////////////////////
bool AudioDevice::isDefaultDevice()
{
    auto* instance = getInstance();

    if (!instance || !instance->m_playbackDevice)
        return false;

    // We don't want to consider the null device as a default
    // since it is used either as a fallback when other backends
    // don't provide devices themselves or when the user
    // explicitly requests it to discard audio data
    return (instance->m_context->backend != ma_backend_null) && (instance->m_playbackDevice->playback.pID == nullptr);
}


////////////////////////////////////////////////////////////
void AudioDevice::setNotificationCallback(PlaybackDevice::NotificationCallback callback)
{
    auto&                 notificationCallback = getNotificationCallback();
    const std::lock_guard lock(notificationCallback.mutex);
    notificationCallback.callback = std::move(callback);
}


////////////////////////////////////////////////////////////
std::optional<std::uint32_t> AudioDevice::getDeviceSampleRate()
{
    auto* instance = getInstance();
    if (instance && instance->m_playbackDevice)
        return instance->m_playbackDevice->sampleRate;

    return std::nullopt;
}


////////////////////////////////////////////////////////////
AudioDevice::ResourceEntryIter AudioDevice::registerResource(void*               resource,
                                                             ResourceEntry::Func deinitializeFunc,
                                                             ResourceEntry::Func reinitializeFunc)
{
    // There should always be an AudioDevice instance when registerResource is called
    auto* instance = getInstance();
    assert(instance && "AudioDevice instance should exist when calling AudioDevice::registerResource");
    const std::lock_guard lock(instance->m_resourcesMutex);
    return instance->m_resources.insert(instance->m_resources.end(), {resource, deinitializeFunc, reinitializeFunc});
}


////////////////////////////////////////////////////////////
void AudioDevice::unregisterResource(AudioDevice::ResourceEntryIter resourceEntry)
{
    // There should always be an AudioDevice instance when unregisterResource is called
    auto* instance = getInstance();
    assert(instance && "AudioDevice instance should exist when calling AudioDevice::unregisterResource");
    const std::lock_guard lock(instance->m_resourcesMutex);
    instance->m_resources.erase(resourceEntry); // NOLINT(performance-unnecessary-value-param)
}


////////////////////////////////////////////////////////////
void AudioDevice::waitForReadingComplete()
{
    // Once we can lock the reading mutex it means the engine read cycle has been completed
    const std::lock_guard lock(getInstance()->m_readingDataMutex);
}


////////////////////////////////////////////////////////////
void AudioDevice::setGlobalVolume(float volume)
{
    // Store the volume in case no audio device exists yet
    getListenerProperties().volume = volume;

    auto* instance = getInstance();

    if (!instance || !instance->m_engine)
        return;

    if (const auto result = ma_device_set_master_volume(ma_engine_get_device(&*instance->m_engine), volume * 0.01f);
        result != MA_SUCCESS)
        err() << "Failed to set audio device master volume: " << ma_result_description(result) << std::endl;
}


////////////////////////////////////////////////////////////
float AudioDevice::getGlobalVolume()
{
    return getListenerProperties().volume;
}


////////////////////////////////////////////////////////////
void AudioDevice::setPosition(const Vector3f& position)
{
    // Store the position in case no audio device exists yet
    getListenerProperties().position = position;

    auto* instance = getInstance();

    if (!instance || !instance->m_engine)
        return;

    ma_engine_listener_set_position(&*instance->m_engine, 0, position.x, position.y, position.z);
}


////////////////////////////////////////////////////////////
Vector3f AudioDevice::getPosition()
{
    return getListenerProperties().position;
}


////////////////////////////////////////////////////////////
void AudioDevice::setDirection(const Vector3f& direction)
{
    // Store the direction in case no audio device exists yet
    getListenerProperties().direction = direction;

    auto* instance = getInstance();

    if (!instance || !instance->m_engine)
        return;

    ma_engine_listener_set_direction(&*instance->m_engine, 0, direction.x, direction.y, direction.z);
}


////////////////////////////////////////////////////////////
Vector3f AudioDevice::getDirection()
{
    return getListenerProperties().direction;
}


////////////////////////////////////////////////////////////
void AudioDevice::setVelocity(const Vector3f& velocity)
{
    // Store the velocity in case no audio device exists yet
    getListenerProperties().velocity = velocity;

    auto* instance = getInstance();

    if (!instance || !instance->m_engine)
        return;

    ma_engine_listener_set_velocity(&*instance->m_engine, 0, velocity.x, velocity.y, velocity.z);
}


////////////////////////////////////////////////////////////
Vector3f AudioDevice::getVelocity()
{
    return getListenerProperties().velocity;
}


////////////////////////////////////////////////////////////
void AudioDevice::setCone(const Listener::Cone& cone)
{
    // Store the cone in case no audio device exists yet
    getListenerProperties().cone = cone;

    auto* instance = getInstance();

    if (!instance || !instance->m_engine)
        return;

    ma_engine_listener_set_cone(&*instance->m_engine,
                                0,
                                std::clamp(cone.innerAngle, Angle::Zero, degrees(360.f)).asRadians(),
                                std::clamp(cone.outerAngle, Angle::Zero, degrees(360.f)).asRadians(),
                                cone.outerGain);
}


////////////////////////////////////////////////////////////
Listener::Cone AudioDevice::getCone()
{
    return getListenerProperties().cone;
}


////////////////////////////////////////////////////////////
void AudioDevice::setUpVector(const Vector3f& upVector)
{
    // Store the up vector in case no audio device exists yet
    getListenerProperties().upVector = upVector;

    auto* instance = getInstance();

    if (!instance || !instance->m_engine)
        return;

    ma_engine_listener_set_world_up(&*instance->m_engine, 0, upVector.x, upVector.y, upVector.z);
}


////////////////////////////////////////////////////////////
Vector3f AudioDevice::getUpVector()
{
    return getListenerProperties().upVector;
}


////////////////////////////////////////////////////////////
std::optional<ma_device_id> AudioDevice::getSelectedDeviceId() const
{
    const auto& selection = getCurrentDeviceSelection();

    // If no device has been selected by the user yet, use the default device
    if (!selection.selection)
        return std::nullopt;

    const auto devices = getAvailableDevices();

    const auto iter = std::find_if(devices.begin(),
                                   devices.end(),
                                   [&selection](const auto& device) { return device.name == *selection.selection; });

    if (iter != devices.end())
        return iter->id;

    return std::nullopt;
}


////////////////////////////////////////////////////////////
bool AudioDevice::initialize()
{
    // Create the context
    m_context.emplace();

    auto contextConfig                         = ma_context_config_init();
    contextConfig.pLog                         = &*m_log;
    std::uint32_t                  deviceCount = 0;
    const auto                     nullBackend = ma_backend_null;
    std::vector<const ma_backend*> backendLists;

    if (!getCurrentDeviceSelection().useNull)
        backendLists.push_back(nullptr);

    backendLists.push_back(&nullBackend);

    for (const auto* backendList : backendLists)
    {
        // We can set backendCount to 1 since it is ignored when backends is set to nullptr
        if (const auto result = ma_context_init(backendList, 1, &contextConfig, &*m_context); result != MA_SUCCESS)
        {
            m_context.reset();
            err() << "Failed to initialize the audio playback context: " << ma_result_description(result) << std::endl;
            return false;
        }

        // Count the playback devices
        if (const auto result = ma_context_get_devices(&*m_context, nullptr, &deviceCount, nullptr, nullptr);
            result != MA_SUCCESS)
        {
            err() << "Failed to get audio playback devices: " << ma_result_description(result) << std::endl;
            return false;
        }

        // Check if there are audio playback devices available on the system
        if (deviceCount > 0)
            break;

        // Warn if no devices were found using the default backend list
        if (backendList == nullptr)
            err() << "No audio playback devices available on the system" << std::endl;

        // Clean up the context if we didn't find any devices
        ma_context_uninit(&*m_context);
    }

    // If the NULL audio backend also doesn't provide a device we give up
    if (deviceCount == 0)
    {
        m_context.reset();
        return false;
    }

    if (!getCurrentDeviceSelection().useNull && (m_context->backend == ma_backend_null))
        err() << "Using NULL audio playback device, even though it wasn't requested" << std::endl;

    const auto deviceId = getSelectedDeviceId();

    // Create the playback device
    m_playbackDevice.emplace();

    auto playbackDeviceConfig         = ma_device_config_init(ma_device_type_playback);
    playbackDeviceConfig.dataCallback = [](ma_device* device, void* output, const void*, std::uint32_t frameCount)
    {
        auto& audioDevice = *static_cast<AudioDevice*>(device->pUserData);

        if (audioDevice.m_engine)
        {
            const std::lock_guard lock(audioDevice.m_readingDataMutex);
            if (const auto result = ma_engine_read_pcm_frames(&*audioDevice.m_engine, output, frameCount, nullptr);
                result != MA_SUCCESS)
                err() << "Failed to read PCM frames from audio engine: " << ma_result_description(result) << std::endl;
        }
    };
    playbackDeviceConfig.notificationCallback = [](const ma_device_notification* notification)
    {
        auto&                 notificationCallback = getNotificationCallback();
        const std::lock_guard lock(notificationCallback.mutex);
        const auto&           callback = notificationCallback.callback;

        if (!callback)
            return;

        switch (notification->type)
        {
            case ma_device_notification_type_started:
                callback(PlaybackDevice::Notification::DeviceStarted);
                break;
            case ma_device_notification_type_stopped:
                callback(PlaybackDevice::Notification::DeviceStopped);
                break;
            case ma_device_notification_type_rerouted:
                callback(PlaybackDevice::Notification::DeviceRerouted);
                break;
            case ma_device_notification_type_interruption_began:
                callback(PlaybackDevice::Notification::DeviceInterruptionBegan);
                break;
            case ma_device_notification_type_interruption_ended:
                callback(PlaybackDevice::Notification::DeviceInterruptionEnded);
                break;
            case ma_device_notification_type_unlocked:
                callback(PlaybackDevice::Notification::DeviceUnlocked);
                break;
            default:
                break;
        }
    };
    playbackDeviceConfig.pUserData          = this;
    playbackDeviceConfig.playback.format    = ma_format_f32;
    playbackDeviceConfig.playback.pDeviceID = deviceId ? &*deviceId : nullptr;

    // Set the period size to 64 frames worth of data
    // This value serves as a buffer size hint to the device driver but
    // will be clamped to stay within valid minimum and maximum values
    // The value also determines the rate at which data is pulled through
    // the audio node graph
    // Leaving this value at the default of 0 would instruct miniaudio to
    // automatically determine how much data it should attempt to pull
    // through the node graph every time new data is required
    // When playing very short audio clips with a low frame count the total
    // number of frames might not be enough to fill the allocated buffer
    // This is more likely the higher the device sample rate is due to a
    // bigger frame buffer being allocated to accommodate higher sample rate data
    // Testing shows that if the buffer cannot be entirely filled with data,
    // playing the short audio clip will lead to no audio being output until
    // enough data has been pulled through the node graph to fill an entire
    // buffer worth of data, subsequent playing of the audio clip after the
    // buffer has already been filled the first time plays without issues
    // In order to support playing short audio clips we therefore have to
    // explicitly set periodSizeInFrames to a low value to ensure that initial
    // data does not get stuck in the buffer which would lead to no output
    // Decreasing periodSizeInFrames technically does increase CPU load since
    // data is pulled through the node graph more frequently but empirical
    // testing shows that this additional overhead is not significant
    // If this does cause issues we would have to expose setting this value
    // through the public API so the developer can set it to an appropriate
    // value depending on the audio data they intend to play
    playbackDeviceConfig.periodSizeInFrames = 64;

    if (const auto result = ma_device_init(&*m_context, &playbackDeviceConfig, &*m_playbackDevice); result != MA_SUCCESS)
    {
        m_playbackDevice.reset();
        err() << "Failed to initialize the audio playback device: " << ma_result_description(result) << std::endl;
        return false;
    }

    // Create the engine
    auto engineConfig          = ma_engine_config_init();
    engineConfig.pContext      = &*m_context;
    engineConfig.pDevice       = &*m_playbackDevice;
    engineConfig.listenerCount = 1;

    m_engine.emplace();

    if (const auto result = ma_engine_init(&engineConfig, &*m_engine); result != MA_SUCCESS)
    {
        m_engine.reset();
        err() << "Failed to initialize the audio engine: " << ma_result_description(result) << std::endl;
        return false;
    }

    // Set master volume, position, velocity, cone and world up vector
    if (const auto result = ma_device_set_master_volume(ma_engine_get_device(&*m_engine),
                                                        getListenerProperties().volume * 0.01f);
        result != MA_SUCCESS)
        err() << "Failed to set audio device master volume: " << ma_result_description(result) << std::endl;

    ma_engine_listener_set_position(&*m_engine,
                                    0,
                                    getListenerProperties().position.x,
                                    getListenerProperties().position.y,
                                    getListenerProperties().position.z);
    ma_engine_listener_set_velocity(&*m_engine,
                                    0,
                                    getListenerProperties().velocity.x,
                                    getListenerProperties().velocity.y,
                                    getListenerProperties().velocity.z);
    ma_engine_listener_set_cone(&*m_engine,
                                0,
                                getListenerProperties().cone.innerAngle.asRadians(),
                                getListenerProperties().cone.outerAngle.asRadians(),
                                getListenerProperties().cone.outerGain);
    ma_engine_listener_set_world_up(&*m_engine,
                                    0,
                                    getListenerProperties().upVector.x,
                                    getListenerProperties().upVector.y,
                                    getListenerProperties().upVector.z);

    return true;
}


////////////////////////////////////////////////////////////
AudioDevice*& AudioDevice::getInstance()
{
    static AudioDevice* instance{};
    return instance;
}


////////////////////////////////////////////////////////////
AudioDevice::ListenerProperties& AudioDevice::getListenerProperties()
{
    static ListenerProperties properties;
    return properties;
}

} // namespace sf::priv
