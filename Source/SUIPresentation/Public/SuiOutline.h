#pragma once

#include "CoreMinimal.h"

/**
 * Friend/foe outlines: unit models write a custom-depth stencil value, and the post-process material
 * M_SUI_Outline draws a constant-width edge around each silhouette in that value's colour. The edge is hidden where
 * the planet or a nearer hull covers the ship. Works on any model or material, bought assets included.
 */
namespace SuiOutline
{
	enum EStencil : uint8
	{
		None = 0,
		Friendly = 1,
		Enemy = 2,
		FriendlyHighlight = 3, // selected
		EnemyHighlight = 4,    // locked target
	};

	inline uint8 StencilFor(bool bFriendly, bool bHighlighted)
	{
		return bFriendly ? (bHighlighted ? FriendlyHighlight : Friendly) : (bHighlighted ? EnemyHighlight : Enemy);
	}

	/** The outline a unit gets: none when outlines are off or it is dead. Green for the local side, red otherwise. */
	inline uint8 StencilFor(bool bEnabled, bool bAlive, FName Faction, FName LocalFaction, bool bHighlighted)
	{
		if (!bEnabled || !bAlive) return None;
		return StencilFor(Faction == LocalFaction, bHighlighted);
	}
}
