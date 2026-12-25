#include "World/RallyPlayerController.h"

#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "InputAction.h"
#include "InputMappingContext.h"

void ARallyPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	ULocalPlayer* Local = GetLocalPlayer();
	if (!Local || !Local->IsPrimaryPlayer()) return;
	UEnhancedInputComponent* Enhanced = Cast<UEnhancedInputComponent>(InputComponent);
	auto* Subsystem = Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	if (!ensure(Enhanced && Subsystem)) return;

	ClearMapping();
	Mapping = NewObject<UInputMappingContext>(this, NAME_None, RF_Transient);
	const auto Bind = [this, Enhanced](const FKey& Key, EControl Control)
	{
		UInputAction* Action = NewObject<UInputAction>(Mapping, NAME_None, RF_Transient);
		Action->ValueType = EInputActionValueType::Boolean;
		Mapping->MapKey(Action, Key);
		Enhanced->BindAction(Action, ETriggerEvent::Started, this, &ThisClass::Press, Control);
	};
	Bind(EKeys::SpaceBar, EControl::Toss);
	Bind(EKeys::Escape, EControl::Pause);
	Bind(EKeys::P, EControl::Pause);
	Bind(EKeys::Up, EControl::Drive);
	Bind(EKeys::Down, EControl::Push);
	Bind(EKeys::I, EControl::Loop);
	Bind(EKeys::K, EControl::Chop);
	Bind(EKeys::J, EControl::Smash);
	Bind(EKeys::F, EControl::Flick);
	Bind(EKeys::L, EControl::Lob);
	Bind(EKeys::H, EControl::Block);
	Subsystem->AddMappingContext(Mapping, 0);
}

void ARallyPlayerController::ClearMapping()
{
	if (!Mapping) return;
	if (auto* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetLocalPlayer()))
	{
		Subsystem->RemoveMappingContext(Mapping);
	}
	Mapping = nullptr;
}

void ARallyPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
	ClearMapping();
	Super::EndPlay(Reason);
}

void ARallyPlayerController::Press(EControl Control)
{
	using namespace Rally;
	const auto Stroke = [this](EStroke Kind)
	{
		Pending.Intent = Kind;
		Pending.Stroke = StrokeMotion(Kind, 0., 1.);
	};
	switch (Control)
	{
	case EControl::Pause: Pending.bPause = true; break;
	case EControl::Toss: Pending.bMain = true; break;
	case EControl::Drive: Stroke(EStroke::Drive); break;
	case EControl::Push: Stroke(EStroke::Push); break;
	case EControl::Loop: Stroke(EStroke::Loop); break;
	case EControl::Chop: Stroke(EStroke::Chop); break;
	case EControl::Smash: Stroke(EStroke::Smash); break;
	case EControl::Flick: Stroke(EStroke::Flick); break;
	case EControl::Lob: Stroke(EStroke::Lob); break;
	case EControl::Block: Stroke(EStroke::Block); break;
	}
}

Rally::FPracticeKeys ARallyPlayerController::ConsumeKeys()
{
	Rally::FPracticeKeys Keys = Pending;
	Pending = {};
	Keys.bBackhand = IsInputKeyDown(EKeys::B);
	Keys.Depth = double(IsInputKeyDown(EKeys::S)) - double(IsInputKeyDown(EKeys::W));
	const int32 Aim = int32(IsInputKeyDown(EKeys::Right)) - int32(IsInputKeyDown(EKeys::Left));
	Keys.Stroke.Y = 0.5 * Aim * Keys.Stroke.X;
	return Keys;
}
