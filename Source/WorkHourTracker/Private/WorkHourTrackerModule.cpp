#include "Brushes/SlateRoundedBoxBrush.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "GeneralProjectSettings.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "ToolMenus.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

class FWorkHourTrackerModule : public IModuleInterface
{
    // Stop counting after this long with no mouse or keyboard input.
    static constexpr double IdleLimit = 300.0;
    static constexpr double AutoSaveEvery = 60.0;
    // Space before the clock. Raise it to move the clock right, toward Settings.
    static constexpr float PushRight = 120.0f;

    // Dark rounded panel using the editor's theme color.
    const FSlateRoundedBoxBrush Panel{FStyleColors::Recessed, 6.0f, FStyleColors::InputOutline, 1.0f};

    FString SavePath;
    double Saved = 0.0;     // seconds already on disk
    double Pending = 0.0;   // seconds not written yet
    double Session = 0.0;
    double LastTick = 0.0;
    double SinceSave = 0.0;
    bool bCounting = false;
    FTSTicker::FDelegateHandle TickHandle;

public:
    virtual void StartupModule() override
    {
        if (IsRunningCommandlet()) return;

        // Stored in the OS user's settings folder, so each user has their own total
        // and it is never committed to source control with the project.
        const FGuid Id = GetDefault<UGeneralProjectSettings>()->ProjectID;
        const FString Key = Id.IsValid() ? Id.ToString() : FString(FApp::GetProjectName());
        SavePath = FPaths::Combine(FPlatformProcess::UserSettingsDir(),
                                   TEXT("WorkHourTracker"), Key + TEXT(".txt"));

        ReadTotal(Saved);
        LastTick = FPlatformTime::Seconds();
        TickHandle = FTSTicker::GetCoreTicker().AddTicker(
            FTickerDelegate::CreateRaw(this, &FWorkHourTrackerModule::Tick), 1.0f);

        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(
            this, &FWorkHourTrackerModule::RegisterToolbar));
    }

    virtual void ShutdownModule() override
    {
        if (IsRunningCommandlet()) return;

        FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
        Save();
        UToolMenus::UnRegisterStartupCallback(this);
        UToolMenus::UnregisterOwner(this);
    }

private:
    bool Tick(float)
    {
        const double Now = FPlatformTime::Seconds();
        // The clamp stops a sleeping computer from adding hours.
        const double Delta = FMath::Min(Now - LastTick, 5.0);
        LastTick = Now;

        bCounting = false;
        if (FSlateApplication::IsInitialized() && FPlatformApplicationMisc::IsThisApplicationForeground())
        {
            FSlateApplication& Slate = FSlateApplication::Get();
            bCounting = Slate.GetCurrentTime() - Slate.GetLastUserInteractionTime() < IdleLimit;
        }

        if (bCounting)
        {
            Pending += Delta;
            Session += Delta;
        }

        SinceSave += Delta;
        if (SinceSave >= AutoSaveEvery) Save();
        return true;
    }

    // False only if a file exists but cannot be read, so it is never overwritten.
    bool ReadTotal(double& Out) const
    {
        Out = 0.0;
        if (!IFileManager::Get().FileExists(*SavePath)) return true;

        FString Text;
        return FFileHelper::LoadFileToString(Text, *SavePath)
            && LexTryParseString(Out, *Text.TrimStartAndEnd());
    }

    void Save()
    {
        SinceSave = 0.0;
        if (Pending <= 0.0) return;

        // Re-read first, so two open editors add up instead of overwriting.
        double OnDisk = 0.0;
        if (!ReadTotal(OnDisk)) return;

        const double NewTotal = OnDisk + Pending;
        const FString Temp = SavePath + TEXT(".tmp");
        if (FFileHelper::SaveStringToFile(FString::Printf(TEXT("%.0f"), NewTotal), *Temp)
            && IFileManager::Get().Move(*SavePath, *Temp))
        {
            Saved = NewTotal;
            Pending = 0.0;
        }
    }

    static FString HHMMSS(double Seconds)
    {
        const int64 Total = static_cast<int64>(Seconds);
        return FString::Printf(TEXT("%02lld:%02lld:%02lld"), Total / 3600, (Total / 60) % 60, Total % 60);
    }

    static FString HHMM(double Seconds)
    {
        const int64 Minutes = static_cast<int64>(Seconds) / 60;
        return FString::Printf(TEXT("%02lld:%02lld"), Minutes / 60, Minutes % 60);
    }

    void RegisterToolbar()
    {
        FToolMenuOwnerScoped Owner(this);
        UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.LevelEditorToolBar.User");
        FToolMenuSection& Section = Menu->FindOrAddSection("WorkHourTracker");

        TSharedPtr<SBorder> Clock;
        SAssignNew(Clock, SBorder)
            .BorderImage(&Panel)
            .Padding(FMargin(10.f, 2.f))
            .ToolTipText_Lambda([this]()
            {
                return FText::FromString(bCounting ? TEXT("Counting") : TEXT("Paused (idle or in background)"));
            });

        const TWeakPtr<SBorder> WeakClock = Clock;

        // One labelled readout: small colored caption, then big digits.
        auto MakeReadout = [WeakClock](const TCHAR* Label, const FSlateColor& Accent, TFunction<double()> Seconds)
        {
            return SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
                    .ColorAndOpacity(Accent)
                    .Text(FText::FromString(Label))
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Mono", 14))
                    .ColorAndOpacity(FStyleColors::ForegroundHover)
                    .Text_Lambda([WeakClock, Seconds]()
                    {
                        const TSharedPtr<SBorder> Pinned = WeakClock.Pin();
                        const bool bHovered = Pinned.IsValid() && Pinned->IsHovered();
                        return FText::FromString(bHovered ? HHMMSS(Seconds()) : HHMM(Seconds()));
                    })
                ];
        };

        Clock->SetContent(
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
            [
                SNew(SImage)
                .Image(FAppStyle::Get().GetBrush("Icons.Recent"))
                .ColorAndOpacity_Lambda([this]()
                {
                    if (!bCounting) return FSlateColor::UseSubduedForeground();
                    // Gentle pulse while the clock is running.
                    const float Alpha = 0.7f + 0.3f * FMath::Sin(static_cast<float>(FMath::Fmod(FPlatformTime::Seconds() * 3.0, 2.0 * PI)));
                    return FSlateColor(FStyleColors::AccentGreen.GetColor(FWidgetStyle()).CopyWithNewOpacity(Alpha));
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                MakeReadout(TEXT("SESSION"), FStyleColors::AccentGreen, [this]() { return Session; })
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10.f, 0.f)
            [
                SNew(SImage)
                .Image(FAppStyle::Get().GetBrush("WhiteBrush"))
                .DesiredSizeOverride(FVector2D(1.0, 18.0))
                .ColorAndOpacity(FSlateColor::UseSubduedForeground())
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                MakeReadout(TEXT("TOTAL"), FStyleColors::AccentBlue, [this]() { return Saved + Pending; })
            ]);

        TSharedRef<SWidget> Widget =
            SNew(SBox)
            .VAlign(VAlign_Center)
            .Padding(FMargin(PushRight, 0.f, 8.f, 0.f))
            [
                Clock.ToSharedRef()
            ];

        Section.AddEntry(FToolMenuEntry::InitWidget("WorkHourClock", Widget, FText::GetEmpty(), true));
    }
};

IMPLEMENT_MODULE(FWorkHourTrackerModule, WorkHourTracker)
