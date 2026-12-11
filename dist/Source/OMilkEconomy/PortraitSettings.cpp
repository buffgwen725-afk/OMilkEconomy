#include "OME/PortraitSettings.h"

namespace OME
{
    const CaptureSettings& CaptureSettings::Get()
    {
        static const CaptureSettings settings;
        return settings;
    }
}
