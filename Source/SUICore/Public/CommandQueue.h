#pragma once

#include "CoreMinimal.h"
#include "SimCommands.h"
#include "SimClock.h"

/** Holds commands until their tick and runs them on it. A command scheduled in the past runs on the current tick. */
class SUICORE_API FCommandQueue
{
public:
	explicit FCommandQueue(const FSimClock& InClock) : Clock(InClock) {}

	/** Called for every command, in enqueue order, on its tick. */
	TMulticastDelegate<void(const FSimCommandRef&)> OnCommandDispatched;

	void Enqueue(const FSimCommandRef& Command);

	/** Dispatches every command scheduled for Tick. Returns how many ran. */
	int32 ProcessTick(uint32 Tick);

	int32 PendingCount() const;

	/** Drops every queued command but keeps the dispatch subscribers - the sim's handler, the recorder. */
	void ClearPending();
	/** Drops queued commands and unsubscribes everyone. */
	void Reset();

private:
	const FSimClock& Clock;
	TMap<uint32, TArray<FSimCommandRef>> Pending;
	TArray<FSimCommandRef> CurrentTickBuffer;
};

/** Records every dispatched command for replays and bug reproduction. */
class SUICORE_API FCommandRecorder
{
public:
	explicit FCommandRecorder(FCommandQueue& InQueue);
	~FCommandRecorder();

	FCommandRecorder(const FCommandRecorder&) = delete;
	FCommandRecorder& operator=(const FCommandRecorder&) = delete;

	bool bIsRecording = true;

	const TArray<FSimCommandRef>& GetRecorded() const { return Recorded; }
	int32 Num() const { return Recorded.Num(); }
	void Clear() { Recorded.Reset(); }

	/** Re-enqueues every recorded command, shifted by TickOffset. */
	void ReplayIntoQueue(uint32 TickOffset = 0);

private:
	FCommandQueue& Queue;
	FDelegateHandle Handle;
	TArray<FSimCommandRef> Recorded;
};
