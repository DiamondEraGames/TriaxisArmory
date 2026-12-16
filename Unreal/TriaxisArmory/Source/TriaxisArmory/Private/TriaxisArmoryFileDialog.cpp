// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryFileDialog.h"

#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <shobjidl.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace TriaxisArmoryFileDialogLocals
{
	FString WithBlendExtension(const FString& Path)
	{
		return FPaths::GetExtension(Path).Equals(TEXT("blend"), ESearchCase::IgnoreCase) ? Path : Path + TEXT(".blend");
	}

	const void* ParentWindow()
	{
		return FSlateApplication::IsInitialized() ? FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr) : nullptr;
	}

#if PLATFORM_WINDOWS
	/** The Windows file dialog in save mode without its "replace?" question, its OK button labelled "Import Here". */
	bool PickWindows(const FString& Title, const FString& DefaultFile, FString& OutPath, bool& bOutShown)
	{
		bOutShown = false;
		IFileSaveDialog* Dialog = nullptr;
		if (FAILED(::CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&Dialog))) || !Dialog)
		{
			return false;
		}
		DWORD Options = 0;
		Dialog->GetOptions(&Options);
		Options &= ~FOS_OVERWRITEPROMPT;
		Options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOREADONLYRETURN;
		Dialog->SetOptions(Options);
		Dialog->SetTitle(*Title);
		Dialog->SetOkButtonLabel(TEXT("Import Here"));
		Dialog->SetFileNameLabel(TEXT("Blender file:"));
		const COMDLG_FILTERSPEC Filters[] = { { TEXT("Blender files (*.blend)"), TEXT("*.blend") } };
		Dialog->SetFileTypes(UE_ARRAY_COUNT(Filters), Filters);
		Dialog->SetDefaultExtension(TEXT("blend"));
		if (!DefaultFile.IsEmpty())
		{
			FString Folder = FPaths::ConvertRelativePathToFull(FPaths::GetPath(DefaultFile));
			Folder.ReplaceInline(TEXT("/"), TEXT("\\"));
			IShellItem* FolderItem = nullptr;
			if (SUCCEEDED(::SHCreateItemFromParsingName(*Folder, nullptr, IID_PPV_ARGS(&FolderItem))) && FolderItem)
			{
				Dialog->SetFolder(FolderItem);
				FolderItem->Release();
			}
			Dialog->SetFileName(*FPaths::GetCleanFilename(DefaultFile));
		}
		bOutShown = true;
		bool bPicked = false;
		if (SUCCEEDED(Dialog->Show(static_cast<HWND>(const_cast<void*>(ParentWindow())))))
		{
			IShellItem* Result = nullptr;
			if (SUCCEEDED(Dialog->GetResult(&Result)) && Result)
			{
				PWSTR Path = nullptr;
				if (SUCCEEDED(Result->GetDisplayName(SIGDN_FILESYSPATH, &Path)) && Path)
				{
					OutPath = WithBlendExtension(FString(Path));
					FPaths::NormalizeFilename(OutPath);
					::CoTaskMemFree(Path);
					bPicked = true;
				}
				Result->Release();
			}
		}
		Dialog->Release();
		return bPicked;
	}
#endif
}

bool TriaxisArmoryFileDialog::PickBlendFile(const FString& Title, const FString& DefaultFile, FString& OutPath)
{
	using namespace TriaxisArmoryFileDialogLocals;
#if PLATFORM_WINDOWS
	bool bShown = false;
	const bool bPicked = PickWindows(Title, DefaultFile, OutPath, bShown);
	if (bShown)
	{
		return bPicked;
	}
#endif
	IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
	if (!Desktop)
	{
		return false;
	}
	TArray<FString> Files;
	const bool bOk = Desktop->SaveFileDialog(ParentWindow(), Title, FPaths::GetPath(DefaultFile), FPaths::GetCleanFilename(DefaultFile),
		TEXT("Blender files (*.blend)|*.blend"), EFileDialogFlags::None, Files);
	if (!bOk || Files.Num() == 0)
	{
		return false;
	}
	OutPath = WithBlendExtension(FPaths::ConvertRelativePathToFull(Files[0]));
	return true;
}
