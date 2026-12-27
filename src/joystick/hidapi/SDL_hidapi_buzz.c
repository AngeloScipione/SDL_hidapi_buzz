/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#ifdef SDL_JOYSTICK_HIDAPI

#include "../../SDL_hints_c.h"
// #include "../../misc/SDL_libusb.h"
#include "../SDL_sysjoystick.h"
#include "SDL_hidapijoystick_c.h"
#include "../../hidapi/SDL_hidapi_c.h"

#ifdef SDL_JOYSTICK_HIDAPI_BUZZ

// Define this if you want to log all packets from the controller
#if 0
#define DEBUG_BUZZ_PROTOCOL
#endif

#define MAX_CONTROLLERS 4
// #define LEDS_REFRESH 16

typedef struct
{
    SDL_JoystickID joysticks[MAX_CONTROLLERS];
    // TO DO: leds
} SDL_DriverBuzz_Context;

static void HIDAPI_DriverBuzz_RegisterHints(SDL_HintCallback callback, void *userdata)
{
    SDL_AddHintCallback(SDL_HINT_JOYSTICK_HIDAPI_BUZZ, callback, userdata);
}

static void HIDAPI_DriverBuzz_UnregisterHints(SDL_HintCallback callback, void *userdata)
{
    SDL_RemoveHintCallback(SDL_HINT_JOYSTICK_HIDAPI_BUZZ, callback, userdata);
}

static bool HIDAPI_DriverBuzz_IsEnabled(void)
{
    return SDL_GetHintBoolean(SDL_HINT_JOYSTICK_HIDAPI_BUZZ,
                              SDL_GetHintBoolean(SDL_HINT_JOYSTICK_HIDAPI,
                                                 SDL_HIDAPI_DEFAULT));
}

static bool HIDAPI_DriverBuzz_IsSupportedDevice(SDL_HIDAPI_Device *device, const char *name, SDL_GamepadType type, Uint16 vendor_id, Uint16 product_id, Uint16 version, int interface_number, int interface_class, int interface_subclass, int interface_protocol)
{
    if (vendor_id == USB_VENDOR_SONY && product_id == USB_PRODUCT_SONY_BUZZ) {
        // Solo con cable para pruebas.
        return true;
    }
    return false;
}

// Por hacer la lógica interna
static bool HIDAPI_DriverBuzz_InitDevice(SDL_HIDAPI_Device *device)
{
    SDL_DriverGameCube_Context *ctx;
    Uint8 packet[37];
    Uint8 *curSlot;
    Uint8 i;
    int size;
    Uint8 rumbleMagic = 0x11;

    ctx = (SDL_DriverGameCube_Context *)SDL_calloc(1, sizeof(*ctx));
    if (!ctx) {
        return false;
    }
    device->context = ctx;

    ctx->rumble[0] = rumbleMagic;

    if (device->vendor_id != USB_VENDOR_NINTENDO) {
        ctx->pc_mode = true;
        ctx->device_per_slot = HIDAPI_DriverGameCube_HasDevicePerSlot(device);
    }

    if (ctx->pc_mode) {
        // Check to see if this firmware supports rumble
        bool rumbleAllowed = false;
        if ((size = SDL_hid_read_timeout(device->dev, packet, sizeof(packet), 10)) > 0) {
#ifdef DEBUG_GAMECUBE_PROTOCOL
            HIDAPI_DumpPacket("Nintendo GameCube packet: size = %d", packet, size);
#endif
            if (size == 9) {
                // This is firmware version 0x7 or newer
                // Rumble is supported if the second USB cable is plugged in
                rumbleAllowed = true;
            }
        }
        if (ctx->device_per_slot) {
            ctx->rumbleAllowed[0] = rumbleAllowed;
            ResetAxisRange(ctx, 0);
            HIDAPI_JoystickConnected(device, &ctx->joysticks[0]);
        } else {
            for (i = 0; i < MAX_CONTROLLERS; ++i) {
                ctx->rumbleAllowed[i] = rumbleAllowed;
                ResetAxisRange(ctx, i);
                HIDAPI_JoystickConnected(device, &ctx->joysticks[i]);
            }
        }
    } else {
        if (!HIDAPI_DriverGameCube_EnableAdapter(device)) {
            return false;
        }

        // Add all the applicable joysticks
        while ((size = SDL_hid_read_timeout(device->dev, packet, sizeof(packet), 0)) > 0) {
#ifdef DEBUG_GAMECUBE_PROTOCOL
            HIDAPI_DumpPacket("Nintendo GameCube packet: size = %d", packet, size);
#endif
            if (size < 37 || packet[0] != 0x21) {
                continue; // Nothing to do yet...?
            }

            // Go through all 4 slots
            curSlot = packet + 1;
            for (i = 0; i < MAX_CONTROLLERS; i += 1, curSlot += 9) {
                ctx->wireless[i] = (curSlot[0] & 0x20) != 0;

                // Only allow rumble if the adapter's second USB cable is connected
                ctx->rumbleAllowed[i] = (curSlot[0] & 0x04) && !ctx->wireless[i];

                if (curSlot[0] & 0x30) { // 0x10 - Wired, 0x20 - Wireless
                    if (ctx->joysticks[i] == 0) {
                        ResetAxisRange(ctx, i);
                        HIDAPI_JoystickConnected(device, &ctx->joysticks[i]);
                    }
                } else {
                    if (ctx->joysticks[i] != 0) {
                        HIDAPI_JoystickDisconnected(device, ctx->joysticks[i]);
                        ctx->joysticks[i] = 0;
                    }
                    continue;
                }
            }
        }
    }

    SDL_AddHintCallback(SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE_RUMBLE_BRAKE,
                        SDL_JoystickGameCubeRumbleBrakeHintChanged, ctx);

    HIDAPI_SetDeviceName(device, "Nintendo GameCube Controller");

    return true;
}

static int HIDAPI_DriverBuzz_GetDevicePlayerIndex(SDL_HIDAPI_Device *device, SDL_JoystickID instance_id)
{
    SDL_DriverBuzz_Context *ctx = (SDL_DriverBuzz_Context *)device->context;
    Uint8 i;

    for (i = 0; i < MAX_CONTROLLERS; ++i) {
        if (instance_id == ctx->joysticks[i]) {
            return i;
        }
    }
    return -1;
}

static void HIDAPI_DriverBuzz_HandleJoystickPacket(SDL_HIDAPI_Device *device, SDL_DriverBuzz_Context *ctx, Uint8 *packet, int size)
{
    SDL_Joystick *joystick;
    Uint8 *curSlot;
    Uint8 i;
    Uint64 timestamp = SDL_GetTicksNS();

    // TO DO averiguar size y packet
    if (size < 21 || packet[0] != 0x21) {
        return; // Nothing to do right now...?
    }

    // Go through all 4 slots
    curSlot = packet + 1;
     // TO DO Valor real curSlot +=
    for (i = 0; i < MAX_CONTROLLERS; i += 1, curSlot += 9) {

            if (ctx->joysticks[i] == 0) {
                HIDAPI_JoystickConnected(device, &ctx->joysticks[i]);
            }
            joystick = SDL_GetJoystickFromID(ctx->joysticks[i]);

            // Hasn't been opened yet, skip
            if (!joystick) {
                continue;
            }
// TO DO off y flag
#define READ_BUTTON(off, flag, button)  \
    SDL_SendJoystickButton(             \
        timestamp,                      \
        joystick,                       \
        button,                         \
        ((curSlot[off] & flag) != 0));
        READ_BUTTON(1, 0x01, 0) // Red provisional
        READ_BUTTON(1, 0x02, 1) // Yellow  provisional
        READ_BUTTON(1, 0x04, 2) // Green  provisional
        READ_BUTTON(1, 0x08, 3) // Orange provisional
        READ_BUTTON(1, 0x10, 4) // Blue  provisional
#undef READ_BUTTON

    }
}

static bool HIDAPI_DriverGameCube_UpdateDevice(SDL_HIDAPI_Device *device)
{
    SDL_DriverGameCube_Context *ctx = (SDL_DriverGameCube_Context *)device->context;
    Uint8 packet[USB_PACKET_LENGTH];
    int size;

    // Read input packet
    while ((size = SDL_hid_read_timeout(device->dev, packet, sizeof(packet), 0)) > 0) {
#ifdef DEBUG_GAMECUBE_PROTOCOL
        HIDAPI_DumpPacket("Nintendo GameCube packet: size = %d", packet, size);
#endif
        if (ctx->pc_mode) {
            if (size == 10) {
                // This is the older firmware
                // The first byte is the index of the connected controller
                // The C stick has an inverted value range compared to the left stick
                HIDAPI_DriverGameCube_HandleJoystickPacket(device, ctx, packet[0] - 1, &packet[1], true);
            } else if (size == 9) {
                // This is the newer firmware (version 0x7)
                // The C stick has the same value range compared to the left stick
                HIDAPI_DriverGameCube_HandleJoystickPacket(device, ctx, 0, packet, false);
            } else {
                // How do we handle this packet?
            }
        } else {
            HIDAPI_DriverGameCube_HandleNintendoPacket(device, ctx, packet, size);
        }
    }

    // PC_Mode rumble needs constant packets in order to keep rumble going
    if (ctx->pc_mode && ctx->rumbleActive && SDL_GetTicks() >= (ctx->pc_rumble_sent + PC_RUMBLE_REFRESH)) {
        HIDAPI_DriverGameCube_SendPCRumble(device, ctx);
    }

    // Write rumble packet
    if (ctx->rumbleUpdate) {
        SDL_HIDAPI_SendRumble(device, ctx->rumble, sizeof(ctx->rumble));
        ctx->rumbleUpdate = false;
    }

    // If we got here, nothing bad happened!
    return true;
}

static bool HIDAPI_DriverGameCube_OpenJoystick(SDL_HIDAPI_Device *device, SDL_Joystick *joystick)
{
    SDL_DriverGameCube_Context *ctx = (SDL_DriverGameCube_Context *)device->context;
    Uint8 i;

    SDL_AssertJoysticksLocked();

    for (i = 0; i < MAX_CONTROLLERS; i += 1) {
        if (joystick->instance_id == ctx->joysticks[i]) {
            joystick->nbuttons = 12;
            joystick->naxes = SDL_GAMEPAD_AXIS_COUNT;
            if (ctx->wireless[i]) {
                joystick->connection_state = SDL_JOYSTICK_CONNECTION_WIRELESS;
            } else {
                joystick->connection_state = SDL_JOYSTICK_CONNECTION_WIRED;
            }
            return true;
        }
    }
    return SDL_SetError("Unexpected player index for GameCube adapter"); // Should never get here!
}

static bool HIDAPI_DriverGameCube_RumbleJoystick(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, Uint16 low_frequency_rumble, Uint16 high_frequency_rumble)
{
    SDL_DriverGameCube_Context *ctx = (SDL_DriverGameCube_Context *)device->context;
    Uint8 i, val;

    SDL_AssertJoysticksLocked();

    if (ctx->pc_mode) {
        for (i = 0; i < MAX_CONTROLLERS; i += 1) {
            if (joystick->instance_id == ctx->joysticks[i]) {
                if (!ctx->rumbleAllowed[i]) {
                    return SDL_SetError("Rumble is disabled because the adapter is not at least of firmware 0x7");
                }
                bool shouldrumble = false, coast = false;
                if (ctx->useRumbleBrake) {
                    coast = (low_frequency_rumble == 0 && high_frequency_rumble > 0);
                }
                shouldrumble = (low_frequency_rumble > 0 || high_frequency_rumble > 0);
                if (coast) {
                    ctx->rumbleActive = false;
                } else if (shouldrumble != ctx->rumbleActive) {
                    ctx->rumbleActive = shouldrumble;
                    HIDAPI_DriverGameCube_SendPCRumble(device, ctx);
                }
                return true;
            }
        }
    } else {
        for (i = 0; i < MAX_CONTROLLERS; i += 1) {
            if (joystick->instance_id == ctx->joysticks[i]) {
                if (ctx->wireless[i]) {
                    return SDL_SetError("Nintendo GameCube WaveBird controllers do not support rumble");
                }
                if (!ctx->rumbleAllowed[i]) {
                    return SDL_SetError("Second USB cable for WUP-028 not connected");
                }
                if (ctx->useRumbleBrake) {
                    if (low_frequency_rumble == 0 && high_frequency_rumble > 0) {
                        val = 0; // if only low is 0 we want to do a regular stop
                    } else if (low_frequency_rumble == 0 && high_frequency_rumble == 0) {
                        val = 2; // if both frequencies are 0 we want to do a hard stop
                    } else {
                        val = 1; // normal rumble
                    }
                } else {
                    val = (low_frequency_rumble > 0 || high_frequency_rumble > 0);
                }
                if (val != ctx->rumble[i + 1]) {
                    ctx->rumble[i + 1] = val;
                    ctx->rumbleUpdate = true;
                }
                return true;
            }
        }
    }

    // Should never get here!
    return SDL_SetError("Couldn't find joystick");
}

static Uint32 HIDAPI_DriverGameCube_GetJoystickCapabilities(SDL_HIDAPI_Device *device, SDL_Joystick *joystick)
{
    SDL_DriverGameCube_Context *ctx = (SDL_DriverGameCube_Context *)device->context;
    Uint32 result = 0;

    SDL_AssertJoysticksLocked();
    Uint8 i;
    if (ctx->pc_mode) {
        for (i = 0; i < MAX_CONTROLLERS; i += 1) {
            if (joystick->instance_id == ctx->joysticks[i]) {
                if (ctx->rumbleAllowed[i]) {
                    result |= SDL_JOYSTICK_CAP_RUMBLE;
                    break;
                }
            }
        }
    } else {
        for (i = 0; i < MAX_CONTROLLERS; i += 1) {
            if (joystick->instance_id == ctx->joysticks[i]) {
                if (!ctx->wireless[i] && ctx->rumbleAllowed[i]) {
                    result |= SDL_JOYSTICK_CAP_RUMBLE;
                    break;
                }
            }
        }
    }

    return result;
}

static void HIDAPI_DriverGameCube_CloseJoystick(SDL_HIDAPI_Device *device, SDL_Joystick *joystick)
{
    SDL_DriverGameCube_Context *ctx = (SDL_DriverGameCube_Context *)device->context;

    // Stop rumble activity
    if (ctx->rumbleUpdate) {
        SDL_HIDAPI_SendRumble(device, ctx->rumble, sizeof(ctx->rumble));
        ctx->rumbleUpdate = false;
    }

    if (ctx->pc_mode && ctx->rumbleActive) {
        ctx->rumbleActive = false;
        HIDAPI_DriverGameCube_SendPCRumble(device, ctx);
    }
}

static void HIDAPI_DriverGameCube_FreeDevice(SDL_HIDAPI_Device *device)
{
    SDL_DriverGameCube_Context *ctx = (SDL_DriverGameCube_Context *)device->context;

    SDL_RemoveHintCallback(SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE_RUMBLE_BRAKE,
                        SDL_JoystickGameCubeRumbleBrakeHintChanged, ctx);
}

SDL_HIDAPI_DeviceDriver SDL_HIDAPI_DriverBuzz = {
    .name = SDL_HINT_JOYSTICK_HIDAPI_BUZZ,
    .enabled = true,
    .RegisterHints = HIDAPI_DriverBuzz_RegisterHints,
    .UnregisterHints = HIDAPI_DriverBuzz_UnregisterHints,
    .IsEnabled = HIDAPI_DriverBuzz_IsEnabled,
    .IsSupportedDevice = HIDAPI_DriverBuzz_IsSupportedDevice,
    .InitDevice = HIDAPI_DriverBuzz_InitDevice,
    .GetDevicePlayerIndex = HIDAPI_DriverGameCube_GetDevicePlayerIndex,
    .UpdateDevice = HIDAPI_DriverGameCube_UpdateDevice,
    .OpenJoystick = HIDAPI_DriverGameCube_OpenJoystick,
    .RumbleJoystick = HIDAPI_DriverGameCube_RumbleJoystick,
    .GetJoystickCapabilities = HIDAPI_DriverGameCube_GetJoystickCapabilities,
    .CloseJoystick = HIDAPI_DriverGameCube_CloseJoystick,
    .FreeDevice = HIDAPI_DriverGameCube_FreeDevice,
};

#endif // SDL_JOYSTICK_HIDAPI_GAMECUBE

#endif // SDL_JOYSTICK_HIDAPI
