/*****************************************************************************\
|   === mouse.c : 2024 ===                                                    |
|                                                                             |
|    Mouse driver implementation as kernel module                  .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

// NOTE: This driver is suspected of causing the keyboard to malfunction
//       and creating various bugs! It seems to incorrectly initialize the
//       mouse and does not work on real hardware. An update is planned.

#include <cpu/ports.h>
#include <gui/vesa.h>
#include <cpu/isr.h>
#include <minilib.h>
#include <system.h>
#include <ktype.h>

#define MOUSE_FLAG_L_BUTTON 0x1
#define MOUSE_FLAG_R_BUTTON 0x2
#define MOUSE_FLAG_M_BUTTON 0x4

typedef struct {
	uint8_t flags;
    int xpos;
    int ypos;
    int zpos;
} mouse_state_t;

enum
{
	COMMAND_NONE = 0,
	COMMAND_RESET,
	COMMAND_SETDEFAULT,
	COMMAND_SETREPORT,
	COMMAND_GETDEVID,
	COMMAND_READDATA,
	COMMAND_SETSAMPRATE, COMMAND_SETSAMPRATE1,
	COMMAND_SETRESOLUTION, COMMAND_SETRESOLUTION1
};

uint8_t g_commandRunning, g_resetStages, g_mouseDeviceID = 0, g_mouseCycle;
int g_mouseAvailable = 0, g_mouseInitted = 0, g_ps2MouseAvail = 0;

mouse_state_t g_currentPacket;
int g_discardPacket;

int IsMouseAvailable() {
	return g_mouseAvailable && g_mouseInitted;
}

//mouse comms//
void MouseWait(uint8_t type)
{
	if (!g_mouseAvailable) return;
	uint32_t _timeout = 1000000;
	
	if (type == 0)
	{
		while (_timeout--)
		{
			if (port_read8 (0x64) & 1) return;
			asm ("pause");
		}
	}
	else
	{
		while (_timeout--)
		{
			if (!(port_read8 (0x64) & 2)) return;
			asm ("pause");
		}
	}
	g_mouseAvailable = 0;
	kprintf("PS/2 mouse took too long to respond, guessed it's not available.\n");
}

void MouseWrite (uint8_t write)
{
	if (!g_mouseAvailable) return;
	MouseWait (1);
	port_write8 (0x64, 0xD4);
	MouseWait (1);
	port_write8 (0x60, write);
}

uint8_t MouseRead()
{
	if (!g_mouseAvailable)
		return 0xFF;
	MouseWait (0);
	return port_read8 (0x60);
}

static const int g_sampleRateValues[] = {10,20,40,60,80,100,200};
int g_mouseSpeedMultiplier = 2, g_mouseSampRate = 6;

int GetMouseSpeedMultiplier()
{
	return g_mouseSpeedMultiplier;
}

#define ARRAY_COUNT(arr) (sizeof(arr) / sizeof((arr)[0]))

int GetMouseSampRateMax()
{
	return ARRAY_COUNT(g_sampleRateValues);
}

void SetMouseSpeedMultiplier(int spd)
{
	spd &= 0b11;
	g_mouseSpeedMultiplier = spd;
	
	if (g_ps2MouseAvail)
	{
		g_commandRunning = COMMAND_SETRESOLUTION;
		MouseWrite(0xE8);
	}
}
void SetMouseSampleRate(int spd)
{
	if (spd < 0) spd = 0;
	if (spd >= GetMouseSampRateMax()) spd = ARRAY_COUNT(g_sampleRateValues);
	g_mouseSampRate = spd;
	
	//send Set Sample Rate command
	if (g_ps2MouseAvail)
	{
		g_commandRunning = COMMAND_SETSAMPRATE;
		MouseWrite(0xF3);
	}
}


void MouseInterruptHandler()
{
	uint8_t b = MouseRead();
	if (g_commandRunning)
	{
		switch (g_commandRunning)
		{
			case COMMAND_RESET: {
				if (b == 0xFA)
				{
					//we are on good terms, return.
					if (g_resetStages <= 3)
					{
						g_resetStages++;
						return;
					}
				}
				else if (b == 0xAA && g_resetStages <= 1)
				{
					g_resetStages = 2;
					return;
				}
				else if (g_resetStages == 2)
				{
					g_resetStages = 3;
					
					//this is the mouse ID
					g_mouseDeviceID = b;
					return;
				}
				else if (g_resetStages == 3)
				{
					//extra data that we do not care about
					g_resetStages = 4;
					g_commandRunning = COMMAND_NONE;
				}
				break;
			}
			case COMMAND_SETDEFAULT: {
				//NanoShell V2 ignores this. Why?
				g_commandRunning = COMMAND_NONE;
				break;
			}
			case COMMAND_SETREPORT: {
				//NanoShell V2 ignores this. Why?
				g_commandRunning = COMMAND_NONE;
				break;
			}
			case COMMAND_SETSAMPRATE: {
				if (b == 0xFA)
				{
					//acknowledged.
					g_commandRunning = COMMAND_SETSAMPRATE1;
					MouseWrite (g_sampleRateValues[g_mouseSampRate]);
				}
				else
					g_commandRunning = COMMAND_NONE;
				break;
			}
			case COMMAND_SETRESOLUTION: {
				if (b == 0xFA)
				{
					//acknowledged.
					g_commandRunning = COMMAND_SETRESOLUTION1;
					MouseWrite (g_mouseSpeedMultiplier);
				}
				else
					g_commandRunning = COMMAND_NONE;
				break;
			}
			case COMMAND_SETSAMPRATE1:
			case COMMAND_SETRESOLUTION1:
			{
				g_commandRunning = COMMAND_NONE;
				break;
			}
			case COMMAND_GETDEVID: {
				//! What if the mouse ID was indeed 0xfa? Probably never the case
				if (b != 0xFA)
					g_mouseDeviceID = b; 
				
				g_commandRunning = COMMAND_NONE;
				break;
			}
		}
	}
	else
	{
		switch (g_mouseCycle)
		{
			case 0:
				g_currentPacket.flags = b;
				g_mouseCycle++;
				g_discardPacket = 0;
				
				if (g_currentPacket.flags & (1 << 6) || g_currentPacket.flags & (1 << 7))
					g_discardPacket = 1;
				
				if (!(g_currentPacket.flags & (1 << 3)))
				{
					// WAIT UNTIL WE GET A 0x8, THEN PROCEED!!!!!!
					// This is a hack, and should not be kept.
					g_mouseCycle = 0;
				}
				break;
			case 1:
				g_currentPacket.xpos += (char) b;
                if (g_currentPacket.xpos < 0)
                    g_currentPacket.xpos = 0;
				g_mouseCycle++;
				break;
			case 2:
				g_currentPacket.ypos -= (char) b;
                if (g_currentPacket.ypos < 0)
                    g_currentPacket.ypos = 0;
				if (g_mouseDeviceID == 0)
				{
					//some mice do not send scroll data too
					g_mouseCycle = 0;
					g_commandRunning = COMMAND_NONE;
					if (g_discardPacket)
					{
						g_discardPacket = 0;
						return;
					}
					// OnUpdateMouse (g_currentPacket.flags, g_currentPacket.xMov, g_currentPacket.yMov, 0);
				}
				else g_mouseCycle++;
				break;
			case 3:
                g_currentPacket.zpos += b;
                if (g_currentPacket.zpos < 0)
                    g_currentPacket.zpos = 0;
				g_mouseCycle = 0;
				g_commandRunning = COMMAND_NONE;
				if (g_discardPacket)
				{
					g_discardPacket = 0;
					return;
				}
				// OnUpdateMouse (g_currentPacket.flags, g_currentPacket.xMov, g_currentPacket.yMov, g_currentPacket.zMov);
				break;
		}
	}
}

#include <kernel/process.h>

#define s() process_sleep(process_get_pid(), 1)

int __init()
{
	g_mouseAvailable = 1;

    mem_set(&g_currentPacket, 0, sizeof(g_currentPacket));
	
	kprintf("Initializing PS/2 mouse driver... (If on real hardware, the OS may stop at this point)");
	//return;//don't have it for now
	
	interrupt_register_handler(IRQ12, MouseInterruptHandler);
	
	uint8_t _status;
	
	// Enable the auxiliary mouse device
	MouseWait (1);
	if (!g_mouseAvailable) return 2;
	port_write8 (0x64, 0xA8);
	
	// Enable the interrupts
	MouseWait (1);
	if (!g_mouseAvailable) return 2;
	port_write8 (0x64, 0x20);
	
	uint8_t b = port_read8 (0x60);
	
	//HACK!!! Some PCs (my HP laptop for instance) will actually return a
	//bitflipped config, so bits 7 and 3 are set.  Just flip the whole byte
	//so everything is in order.
	if ((b & 0x80) && (b & 0x08)) b = ~b;
	//if (b & 0x88) b = ~b;
	_status = (b | 2);
	
	MouseWait (1);
	if (!g_mouseAvailable) return 2;
	port_write8 (0x64, 0x60);
	MouseWait (1);
	if (!g_mouseAvailable) return 2;
	port_write8 (0x60, _status);
	
	//reset mouse
	g_commandRunning = COMMAND_RESET;
	MouseWrite (255);
	
	for (int i = 0; i < 20; i++)
	{
		port_write8(0x80, 0x00); //Wait a few seconds to make sure all the interrupts went through.
	}
	while (g_resetStages < 2) s();
	g_commandRunning = COMMAND_NONE;
	
	//halt for 3 bytes, because we're supposed to get them
	g_resetStages = 4;
	
	//tell the mouse to use default settings
	g_commandRunning = COMMAND_SETDEFAULT;
	MouseWrite (0xF6);
	while (g_commandRunning) s();
	
	g_commandRunning = COMMAND_SETREPORT;
	MouseWrite (0xF4);
	while (g_commandRunning) s();
	
	g_commandRunning = COMMAND_GETDEVID;
	MouseWrite (0xF2);
	while (g_commandRunning) s();
	
	SetMouseSampleRate(6);
	while (g_commandRunning) s();
	
	while (port_read8(0x64) & 2)
		port_read8 (0x60);
	
	if (g_mouseAvailable)
	{
		g_mouseInitted = 1;
		g_ps2MouseAvail = 1;
	}
	else
	{
		kprintf("PS/2 Mouse failed to initialize!");
	}

    return 0;
}

// get/set mouse data
int mouse_call(int thing, int val) {
    switch (thing) {
        case 0: // get x
            return g_currentPacket.xpos;
        case 1: // get y
            return g_currentPacket.ypos;
        case 2: // get button, val = 1 2 3
            if (val == 1)
                return (g_currentPacket.flags & MOUSE_FLAG_L_BUTTON) != 0;
            else if (val == 2)
                return (g_currentPacket.flags & MOUSE_FLAG_R_BUTTON) != 0;
            else if (val == 3)
                return (g_currentPacket.flags & MOUSE_FLAG_M_BUTTON) != 0;
            else
                return 0;
        case 3: // set x
            g_currentPacket.xpos = val;
            return 0;
        case 4: // set y
            g_currentPacket.ypos = val;
            return 0;
        case 5: // reset
            g_currentPacket.xpos = 0;
            g_currentPacket.xpos = 0;
            return 0;
        default:
            return 0;
    }
}

void *__module_func_array[] = {
    (void *) 0xF3A3C4D4, // magic
    mouse_call,
};
