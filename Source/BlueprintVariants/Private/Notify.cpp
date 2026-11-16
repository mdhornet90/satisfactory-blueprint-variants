// In-game notification, ported from the UE4SS proof of concept (~/satisfactory-homegrown-tools/ue4ss/BlueprintRefresher,
// commands `push` and `stackbanner`; ROADMAP "In-game notifications"). Recipe:
//   create BPW_HUDNotification_Default_C, set mTitle and mDescription, put the title in a full-width banner
//   (Border filled with colour slot 0's PrimaryColor, stacked above the content box in a VerticalBox that takes the
//   content box's place on the root canvas), collapse mIconObject, then UFGGameUI::PushNotificationWidget.
// Styling runs before and after the push (as the Lua did); the second pass only recolours.

#include "Notify.h"

#include "BlueprintVariants.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/VerticalBox.h"
#include "Engine/World.h"
#include "FGFactoryColoringTypes.h"
#include "FGGameState.h"
#include "FGHUD.h"
#include "FGPushNotificationWidget.h"
#include "GameFramework/PlayerController.h"
#include "UI/FGGameUI.h"

namespace BlueprintVariants
{
	namespace
	{
		const TCHAR* NotificationClassPath =
			TEXT("/Game/FactoryGame/Interface/UI/InGame/HUDNotifications/BPW_HUDNotification_Default.BPW_HUDNotification_Default_C");

		// Sets a Text or String property; anything else is refused (as the Lua `push` did).
		bool SetTextProperty(UObject* Object, FName Name, const FString& Value)
		{
			FProperty* Prop = Object->GetClass()->FindPropertyByName(Name);
			if (FTextProperty* TextProp = CastField<FTextProperty>(Prop))
			{
				TextProp->SetPropertyValue_InContainer(Object, FText::FromString(Value));
				return true;
			}
			if (FStrProperty* StrProp = CastField<FStrProperty>(Prop))
			{
				StrProp->SetPropertyValue_InContainer(Object, Value);
				return true;
			}
			UE_LOG(LogBlueprintVariants, Warning, TEXT("Notification: %s is %s, not a Text/String property"),
				*Name.ToString(), Prop ? *Prop->GetClass()->GetName() : TEXT("missing"));
			return false;
		}

		// Colour slot 0's PrimaryColor (the left colour of the player's default swatch), read live the same way the POC
		// did: FGGameState.mBuildingColorSlots_Data[0] by reflection. Unset if it can't be read; then the banner is
		// skipped and the plain notification shows (POC parity: no fallback colour).
		TOptional<FLinearColor> BannerColor(UWorld* World, FString& OutWhy)
		{
			AFGGameState* GameState = World ? World->GetGameState<AFGGameState>() : nullptr;
			if (!GameState)
			{
				OutWhy = TEXT("no game state");
				return {};
			}
			FArrayProperty* Prop = FindFProperty<FArrayProperty>(GameState->GetClass(), TEXT("mBuildingColorSlots_Data"));
			FStructProperty* Inner = Prop ? CastField<FStructProperty>(Prop->Inner) : nullptr;
			if (!Inner || Inner->Struct != FFactoryCustomizationColorSlot::StaticStruct())
			{
				OutWhy = TEXT("mBuildingColorSlots_Data not found or not an array of colour slots");
				return {};
			}
			FScriptArrayHelper Slots(Prop, Prop->ContainerPtrToValuePtr<void>(GameState));
			if (Slots.Num() == 0)
			{
				OutWhy = TEXT("no colour slots");
				return {};
			}
			return reinterpret_cast<const FFactoryCustomizationColorSlot*>(Slots.GetRawPtr(0))->PrimaryColor;
		}

		// Returns a reason on failure, empty on success.
		FString StackBanner(UUserWidget* Widget, const FLinearColor& Color)
		{
			UWidgetTree* Tree = Widget->WidgetTree;
			if (!Tree)
			{
				return TEXT("widget has no tree");
			}
			UCanvasPanel* Root = Cast<UCanvasPanel>(Tree->RootWidget);
			if (!Root)
			{
				return TEXT("root is not a canvas");
			}
			UWidget* Title = Tree->FindWidget(TEXT("mTitleObject"));
			if (!Title)
			{
				return TEXT("no mTitleObject");
			}
			UPanelWidget* Existing = Title->GetParent();
			if (UBorder* Banner = Cast<UBorder>(Existing); Banner && Banner->GetFName() == TEXT("TitleBanner"))
			{
				Banner->SetBrushColor(Color); // second pass: already wrapped
				return FString();
			}
			// The canvas child that contains the title.
			UWidget* Holder = Title;
			while (true)
			{
				UPanelWidget* Parent = Holder->GetParent();
				if (!Parent)
				{
					return TEXT("title is not under the root canvas");
				}
				if (Parent == Root)
				{
					break;
				}
				Holder = Parent;
			}
			UCanvasPanelSlot* HolderSlot = Cast<UCanvasPanelSlot>(Holder->Slot);
			if (!HolderSlot)
			{
				return TEXT("content is not on the canvas");
			}
			const FAnchorData Layout = HolderSlot->GetLayout();
			const bool bAutoSize = HolderSlot->GetAutoSize();

			UVerticalBox* Stack = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("BannerStack"));
			UBorder* Banner = Tree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("TitleBanner"));
			if (!Stack || !Banner)
			{
				return TEXT("could not construct the stack or banner");
			}
			Banner->SetBrushColor(Color);
			Banner->SetPadding(FMargin(8.f, 4.f, 20.f, 4.f)); // same as the message column's padding
			Banner->SetVerticalAlignment(VAlign_Center);
			Banner->SetHorizontalAlignment(HAlign_Left);
			Banner->SetContent(Title); // takes the title out of its column
			Stack->AddChild(Banner);
			Stack->AddChild(Holder);   // takes the content box off the canvas
			UCanvasPanelSlot* StackSlot = Root->AddChildToCanvas(Stack);
			if (!StackSlot)
			{
				return TEXT("AddChildToCanvas returned nothing");
			}
			StackSlot->SetLayout(Layout);
			StackSlot->SetAutoSize(bAutoSize);
			return FString();
		}

		// The POC's two style steps, each skipped on its own if it fails:
		//   mTitleObject.stackbanner=primary; mIconObject.visibility=1
		void Style(UUserWidget* Widget, const TOptional<FLinearColor>& Color, const FString& ColorWhy, const TCHAR* When)
		{
			const FString Why = Color.IsSet() ? StackBanner(Widget, Color.GetValue()) : FString::Printf(TEXT("bad colour primary (%s)"), *ColorWhy);
			if (!Why.IsEmpty())
			{
				UE_LOG(LogBlueprintVariants, Warning, TEXT("Notification style mTitleObject.stackbanner=primary skipped (%s): %s"), When, *Why);
			}
			if (Widget->WidgetTree)
			{
				if (UWidget* Icon = Widget->WidgetTree->FindWidget(TEXT("mIconObject")))
				{
					Icon->SetVisibility(ESlateVisibility::Collapsed);
				}
			}
		}
	}

	bool PushNotification(UWorld* World, const FString& Title, const FString& Message)
	{
		APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
		AFGHUD* HUD = PC ? Cast<AFGHUD>(PC->GetHUD()) : nullptr;
		UFGGameUI* GameUI = HUD ? HUD->GetGameUI() : nullptr;
		if (!GameUI)
		{
			UE_LOG(LogBlueprintVariants, Warning, TEXT("Notification not shown: no local player HUD/game UI"));
			return false;
		}
		UClass* Class = LoadClass<UFGPushNotificationWidget>(nullptr, NotificationClassPath);
		if (!Class)
		{
			UE_LOG(LogBlueprintVariants, Warning, TEXT("Notification not shown: class %s not found"), NotificationClassPath);
			return false;
		}
		UFGPushNotificationWidget* Widget = CreateWidget<UFGPushNotificationWidget>(PC, Class);
		if (!Widget)
		{
			UE_LOG(LogBlueprintVariants, Warning, TEXT("Notification not shown: CreateWidget failed"));
			return false;
		}
		FString Text = Message.Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\n"), TEXT("\r\n"));
		SetTextProperty(Widget, TEXT("mTitle"), Title);
		SetTextProperty(Widget, TEXT("mDescription"), Text);
		FString ColorWhy;
		const TOptional<FLinearColor> Color = BannerColor(World, ColorWhy);
		Style(Widget, Color, ColorWhy, TEXT("before push"));
		GameUI->PushNotificationWidget(Widget);
		Style(Widget, Color, ColorWhy, TEXT("after push"));
		return true;
	}
}
