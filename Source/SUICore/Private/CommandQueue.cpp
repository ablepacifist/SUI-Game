#include "CommandQueue.h"

void FCommandQueue::Enqueue(const FSimCommandRef& Command)
{
	if (Command->TargetTick < Clock.CurrentTick)
	{
		Command->TargetTick = Clock.CurrentTick;
	}
	Pending.FindOrAdd(Command->TargetTick).Add(Command);
}

int32 FCommandQueue::ProcessTick(uint32 Tick)
{
	TArray<FSimCommandRef> List;
	if (!Pending.RemoveAndCopyValue(Tick, List))
	{
		return 0;
	}

	// Commands added by a handler while dispatching wait for the next pass.
	CurrentTickBuffer = MoveTemp(List);
	for (const FSimCommandRef& Command : CurrentTickBuffer)
	{
		OnCommandDispatched.Broadcast(Command);
	}
	return CurrentTickBuffer.Num();
}

int32 FCommandQueue::PendingCount() const
{
	int32 Total = 0;
	for (const auto& Pair : Pending)
	{
		Total += Pair.Value.Num();
	}
	return Total;
}

void FCommandQueue::ClearPending()
{
	Pending.Reset();
	CurrentTickBuffer.Reset();
}

void FCommandQueue::Reset()
{
	ClearPending();
	OnCommandDispatched.Clear();
}

FCommandRecorder::FCommandRecorder(FCommandQueue& InQueue)
	: Queue(InQueue)
{
	Handle = Queue.OnCommandDispatched.AddLambda([this](const FSimCommandRef& Command)
	{
		if (bIsRecording)
		{
			Recorded.Add(Command);
		}
	});
}

FCommandRecorder::~FCommandRecorder()
{
	Queue.OnCommandDispatched.Remove(Handle);
}

void FCommandRecorder::ReplayIntoQueue(uint32 TickOffset)
{
	// Copy first: replayed commands are dispatched, and recorded again, later, never while iterating.
	const TArray<FSimCommandRef> ToReplay = Recorded;
	for (const FSimCommandRef& Command : ToReplay)
	{
		Command->TargetTick += TickOffset;
		Queue.Enqueue(Command);
	}
}
