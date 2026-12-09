#include "SuiTestUtils.h"
#include "CommandQueue.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCommandQueueOrderTest, "SUI.Core.CommandQueueExecutesInExactTickOrder", SUI_TEST_FLAGS)
bool FSuiCommandQueueOrderTest::RunTest(const FString& Parameters)
{
	FSimClock Clock;
	FCommandQueue Queue(Clock);
	TArray<FString> Executed;
	Queue.OnCommandDispatched.AddLambda([&Executed](const FSimCommandRef& Cmd)
	{
		if (Cmd->As<FMoveCommand>()) Executed.Add(FString::Printf(TEXT("Move_Tick%u"), Cmd->TargetTick));
		else if (Cmd->As<FAttackCommand>()) Executed.Add(FString::Printf(TEXT("Attack_Tick%u"), Cmd->TargetTick));
	});

	// Enqueued out of order.
	Queue.Enqueue(MakeShared<FMoveCommand>(3, FSimEntityId(1), FVector::ForwardVector));
	Queue.Enqueue(MakeShared<FAttackCommand>(1, FSimEntityId(2), FSimEntityId(3)));
	Queue.Enqueue(MakeShared<FMoveCommand>(2, FSimEntityId(1), FVector::BackwardVector));
	Queue.Enqueue(MakeShared<FAttackCommand>(2, FSimEntityId(2), FSimEntityId(4)));

	TestEqual(TEXT("tick 0 runs nothing"), Queue.ProcessTick(0), 0);
	TestEqual(TEXT("nothing executed yet"), Executed.Num(), 0);

	Clock.AdvanceTick();
	TestEqual(TEXT("tick 1 runs one"), Queue.ProcessTick(Clock.CurrentTick), 1);
	Clock.AdvanceTick();
	TestEqual(TEXT("tick 2 runs two"), Queue.ProcessTick(Clock.CurrentTick), 2);
	Clock.AdvanceTick();
	TestEqual(TEXT("tick 3 runs one"), Queue.ProcessTick(Clock.CurrentTick), 1);

	const TArray<FString> Expected = { TEXT("Attack_Tick1"), TEXT("Move_Tick2"), TEXT("Attack_Tick2"), TEXT("Move_Tick3") };
	TestEqual(TEXT("exact order"), Executed, Expected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCommandQueueClampTest, "SUI.Core.CommandQueueRunsLateCommandsNow", SUI_TEST_FLAGS)
bool FSuiCommandQueueClampTest::RunTest(const FString& Parameters)
{
	FSimClock Clock;
	FCommandQueue Queue(Clock);
	Clock.AdvanceTick();
	Clock.AdvanceTick();
	Clock.AdvanceTick(); // tick 3
	const FSimCommandRef Late = MakeShared<FStopCommand>(1, FSimEntityId(7));
	Queue.Enqueue(Late);
	TestEqual(TEXT("clamped to the current tick"), Late->TargetTick, 3u);
	TestEqual(TEXT("runs on the current tick"), Queue.ProcessTick(3), 1);
	TestEqual(TEXT("nothing left"), Queue.PendingCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCommandRecorderTest, "SUI.Core.CommandRecorderCapturesAndReplays", SUI_TEST_FLAGS)
bool FSuiCommandRecorderTest::RunTest(const FString& Parameters)
{
	FSimClock Clock;
	FCommandQueue Queue(Clock);
	FCommandRecorder Recorder(Queue);

	Queue.Enqueue(MakeShared<FMoveCommand>(1, FSimEntityId(1), FVector(10, 0, 0)));
	Queue.Enqueue(MakeShared<FStopCommand>(2, FSimEntityId(1)));
	Queue.ProcessTick(1);
	Queue.ProcessTick(2);

	TestEqual(TEXT("two recorded"), Recorder.Num(), 2);
	if (Recorder.Num() == 2)
	{
		TestTrue(TEXT("first is a move"), Recorder.GetRecorded()[0]->GetType() == ESimCommandType::Move);
		TestTrue(TEXT("second is a stop"), Recorder.GetRecorded()[1]->GetType() == ESimCommandType::Stop);
	}

	Recorder.ReplayIntoQueue(10);
	TestEqual(TEXT("both pending again"), Queue.PendingCount(), 2);
	TestEqual(TEXT("replayed move runs at tick 11"), Queue.ProcessTick(11), 1);
	TestEqual(TEXT("replayed stop runs at tick 12"), Queue.ProcessTick(12), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFlightInputCommandTest, "SUI.Core.FlightInputCarriesOptionalAimPoint", SUI_TEST_FLAGS)
bool FSuiFlightInputCommandTest::RunTest(const FString& Parameters)
{
	const FFlightInputCommand NoAim(1, FSimEntityId(1), 1.f, 0.f, 0.f, 0.f, false, true, false);
	TestFalse(TEXT("no aim point by default"), NoAim.bHasAimPoint);

	const FVector Aim(100, 20, -5);
	const FFlightInputCommand WithAim(1, FSimEntityId(1), 1.f, 0.f, 0.f, 0.f, false, true, false, FSimEntityId(9), &Aim);
	TestTrue(TEXT("aim point set"), WithAim.bHasAimPoint);
	TestEqual(TEXT("aim point kept"), WithAim.AimPoint, Aim);
	TestEqual(TEXT("lock kept"), WithAim.LockedTargetId.Value, 9);
	return true;
}

#endif
