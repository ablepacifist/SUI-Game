#pragma once

#include "CoreMinimal.h"

/** What the sandbox panel needs from the game mode: the sandbox's name, hint, scenarios and counts, and its button
 *  actions. */
class ISuiSandboxHud
{
public:
	virtual ~ISuiSandboxHud() = default;

	virtual bool IsSandboxActive() const = 0;
	virtual FString GetSandboxTitle() const = 0;
	virtual FString GetSandboxHint() const = 0;
	virtual const TArray<FString>& GetSandboxScenarioNames() const = 0;
	/** The current scenario, 1-based. */
	virtual int32 GetSandboxScenario() const = 0;
	virtual bool SandboxUsesEngage() const = 0;
	virtual FString GetSandboxStatsLine() const = 0;
	/** A second line under the stats, the bomber-kill counter in Possession, or empty. */
	virtual FString GetSandboxExtraLine() const = 0;

	virtual void SandboxLoadScenario(int32 OneBased) = 0;
	virtual void SandboxEngage() = 0;
	virtual void SandboxReset() = 0;
};
