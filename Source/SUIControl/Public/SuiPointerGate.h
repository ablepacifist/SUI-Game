#pragma once

#include "CoreMinimal.h"

/** Keeps HUD clicks from reaching the world. The HUD sets these every frame and the player controller checks them
 *  before selecting, ordering or dropping. */
struct SUICONTROL_API FSuiPointerGate
{
	/** The mouse is over a HUD widget that takes clicks, a panel or a button. */
	static bool bPointerOverHud;
	/** A full-screen menu is open - start, results, pause. */
	static bool bMenuOpen;

	/** World input - selection, orders, a drop - is allowed only when the pointer is clear of the HUD and no menu is up. */
	static bool WorldInputAllowed() { return !bPointerOverHud && !bMenuOpen; }
	static void Reset() { bPointerOverHud = false; bMenuOpen = false; }
};
