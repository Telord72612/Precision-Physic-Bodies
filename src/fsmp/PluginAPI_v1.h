// PluginAPI_v1.h - FSMP's plugin interface (version 1)
#pragma once

template <typename T> class btAlignedObjectArray;
class btCollisionObject;

namespace hdtv1
{

    template <class Event = void>
    class IEventListener
    {
    public:
        virtual void onEvent(const Event&) = 0;
    };

    // Sent right before the physics simulation begins updating.
    // Only forces and torques may be applied during this event.
    struct PreStepEvent
    {
        const btAlignedObjectArray<btCollisionObject*>& objects;
        float timeStep{ 0.0f };
    };

    // Sent right after the physics simulation has finished updating.
    // Read-only in every regard.
    struct PostStepEvent
    {
        const btAlignedObjectArray<btCollisionObject*>& objects;
        float timeStep{ 0.0f };
    };

    using IPreStepListener  = IEventListener<PreStepEvent>;
    using IPostStepListener = IEventListener<PostStepEvent>;

    class PluginInterface
    {
    public:
        enum MessageType : unsigned long
        {
            MSG_STARTUP,
        };

        struct Version
        {
            int major;
            int minor;
            int patch;
        };

        struct VersionInfo
        {
            Version interfaceVersion;
            Version bulletVersion;
        };

    public:
        constexpr static Version INTERFACE_VERSION{ 1, 0, 0 };
        constexpr static Version BULLET_VERSION{ 3, 24, 0 };

    public:
        virtual ~PluginInterface() = default;

        virtual const VersionInfo& getVersionInfo() const = 0;

        virtual void addListener(IPreStepListener*) = 0;
        virtual void removeListener(IPreStepListener*) = 0;

        virtual void addListener(IPostStepListener*) = 0;
        virtual void removeListener(IPostStepListener*) = 0;
    };
}
