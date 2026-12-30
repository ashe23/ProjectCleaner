// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "PjcKept.h"
#include "Misc/PackageName.h"

bool FPjcKept::IsVersionControl() const {
	return Cause == EPjcKeptCause::CheckedOut || Cause == EPjcKeptCause::NotLatest || Cause == EPjcKeptCause::Blocked
		|| Cause == EPjcKeptCause::UsedByBlocked;
}

bool FPjcKept::IsReadOnly() const {
	return Cause == EPjcKeptCause::ReadOnly || Cause == EPjcKeptCause::UsedByReadOnly;
}

bool FPjcKept::CanForceDelete() const {
	return !IsVersionControl() && !IsReadOnly() && Cause != EPjcKeptCause::NotTried && Cause != EPjcKeptCause::FileInUse;
}

FString FPjcKept::GetText() const {
	switch (Cause) {
		case EPjcKeptCause::Referenced : return TEXT("Referenced by ") + FPackageName::GetShortName(Holder);
		case EPjcKeptCause::InMemory :
			{
				// "SkeletalMeshEditor /Engine/Transient.SkeletalMeshEditor_0": the class says enough
				FString Class = Holder;
				Holder.Split(TEXT(" "), &Class, nullptr);
				return Class.IsEmpty() ? FString {TEXT("In use by the editor")} : TEXT("In use by ") + Class;
			}
		default :
			{
				const FString Text = GetLogText();
				return Text.Left(1).ToUpper() + Text.Mid(1);
			}
	}
}

FString FPjcKept::GetLogText() const {
	switch (Cause) {
		case EPjcKeptCause::CheckedOut :	 return TEXT("checked out by ") + (Holder.IsEmpty() ? FString {TEXT("someone else")} : Holder);
		case EPjcKeptCause::NotLatest :		 return TEXT("not at the latest revision");
		case EPjcKeptCause::Blocked :		 return TEXT("blocked by version control");
		case EPjcKeptCause::UsedByBlocked :	 return TEXT("used by ") + FPackageName::GetShortName(Holder) + TEXT(", which version control keeps");
		case EPjcKeptCause::ReadOnly :		 return TEXT("file is read-only");
		case EPjcKeptCause::UsedByReadOnly : return TEXT("used by ") + FPackageName::GetShortName(Holder) + TEXT(", whose file is read-only");
		case EPjcKeptCause::Referenced :	 return TEXT("referenced by ") + Holder;
		case EPjcKeptCause::InMemory :		 return TEXT("in memory by ") + Holder;
		case EPjcKeptCause::LoadFailed :	 return TEXT("loading failed");
		case EPjcKeptCause::Refused :		 return TEXT("the editor does not allow it");
		case EPjcKeptCause::NotTried :		 return TEXT("not tried");
		case EPjcKeptCause::FileInUse :		 return TEXT("in use by another program");
		default :							 return TEXT("reason unknown");
	}
}

FString FPjcKept::GetGroupText() const {
	switch (Cause) {
		case EPjcKeptCause::CheckedOut :	 return TEXT("Checked out by others");
		case EPjcKeptCause::UsedByBlocked :	 return TEXT("Used by assets that version control keeps");
		case EPjcKeptCause::UsedByReadOnly : return TEXT("Used by read-only assets");
		case EPjcKeptCause::Referenced :	 return TEXT("Used by assets that stay");
		case EPjcKeptCause::InMemory :		 return TEXT("In use by the editor");
		default :							 return GetText();
	}
}

FString FPjcKept::GetToDo() const {
	switch (Cause) {
		case EPjcKeptCause::CheckedOut :	 return TEXT("Wait for the check-in, then try again");
		case EPjcKeptCause::NotLatest :		 return TEXT("Sync to latest revision, then try again");
		case EPjcKeptCause::Blocked :		 return TEXT("Check its state in version control");
		case EPjcKeptCause::ReadOnly :		 return TEXT("Make the file writable, then try again");
		case EPjcKeptCause::UsedByBlocked :
		case EPjcKeptCause::UsedByReadOnly : return TEXT("Deleted together with ") + FPackageName::GetShortName(Holder);
		case EPjcKeptCause::Referenced :	 return TEXT("Inspect what references it, or use Force delete");
		case EPjcKeptCause::InMemory :		 return TEXT("Restart the editor, or use Force delete");
		case EPjcKeptCause::Refused :		 return TEXT("Another user can have a lock on it. See Output Log");
		case EPjcKeptCause::NotTried :		 return TEXT("Clean again");
		case EPjcKeptCause::FileInUse :		 return TEXT("Close the program that uses it");
		default :							 return TEXT("See Output Log, or use Force delete");
	}
}
