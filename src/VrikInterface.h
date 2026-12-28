// VrikInterface.h - the VRIK plugin interface
#pragma once

namespace Vrik {

    class IVrikInterface001 {
    public:
        // slot 00
        virtual unsigned int getBuildNumber() = 0;
        // slots 01..04 — settings
        virtual double getSettingDouble(const char* name) = 0;
        virtual void   setSettingDouble(const char* name, double value) = 0;
        virtual void   getSettingString(const char* name, char* buffer, size_t bufferSize) = 0;
        virtual void   setSettingString(const char* name, const char* value) = 0;
        // slots 05..06
        virtual void saveSettings() = 0;
        virtual void restoreSettings() = 0;
        // slots 07..10 — gesture profile registration
        typedef void (*GestureCallback)(int pressCount);
        virtual void addGestureAction(GestureCallback callback, const char* mcmMenuName) = 0;
        virtual void beginGestureProfile() = 0;
        virtual void setProfileAction(int gestureNumber, GestureCallback callback) = 0;
        virtual void endGestureProfile() = 0;
        // slot 11 — THE ONE WE USE: live finger position, 0 = closed .. 1 = open
        virtual float getFingerPos(bool isLeft, int fingerIndex) = 0;
        // slots 12..13
        virtual void setFingerRange(bool isLeft, float min0, float max0, float min1, float max1,
                                    float min2, float max2, float min3, float max3,
                                    float min4, float max4) = 0;
        virtual void restoreFingers(bool isLeft) = 0;
        // ⚠ TRUNCATED — more slots exist upstream (camera offsets etc.). Do not call
        // beyond restoreFingers through this declaration.
    };

    struct VrikMessage {
        enum : unsigned int { kMessage_GetInterface = 0xF2AFAEE6 };
        void* (*getApiFunction)(unsigned int revisionNumber) = nullptr;
    };
}
