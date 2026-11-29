#include "VariantTags.h"

namespace BlueprintVariants
{
	namespace
	{
		// L <-> R keeping case (the side codes are single letters).
		TCHAR SwapSide(TCHAR C)
		{
			switch (C)
			{
			case 'L': return 'R';
			case 'R': return 'L';
			case 'l': return 'r';
			case 'r': return 'l';
			default: return C;
			}
		}

		bool IsSide(TCHAR C) { return C == 'L' || C == 'R' || C == 'l' || C == 'r'; }

		// lib.mjs swapWord for left/right: keeps the case pattern (Left->Right, LEFT->RIGHT, left->right);
		// odd mixes are capitalised.
		FString SwapLeftRight(const FString& W)
		{
			const FString N = W.ToLower() == TEXT("left") ? TEXT("right") : TEXT("left");
			// FString's == ignores case, so it can't tell "left" from "LEFT"; that made every copy say LEFT/RIGHT (2026-11-29).
			if (W.Equals(W.ToUpper(), ESearchCase::CaseSensitive)) return N.ToUpper();
			if (W.Equals(W.ToLower(), ESearchCase::CaseSensitive)) return N;
			return N.Left(1).ToUpper() + N.Mid(1);
		}

		bool IsWordChar(TCHAR C) { return FChar::IsAlnum(C) || C == '_'; } // JS \w

		// lib.mjs: t.replace(/(<what>\w* on the )(left|right)( side)/i, ...), first match only.
		// Returns false if there is no such phrase.
		bool FlipSidePhrase(FString& Text, const TCHAR* What)
		{
			const FString Lower = Text.ToLower();
			const FString Word = What;
			for (int32 I = Lower.Find(Word); I != INDEX_NONE; I = Lower.Find(Word, ESearchCase::CaseSensitive, ESearchDir::FromStart, I + 1))
			{
				int32 J = I + Word.Len();
				while (J < Lower.Len() && IsWordChar(Lower[J])) ++J;
				if (Lower.Mid(J, 8) != TEXT(" on the ")) continue;
				const int32 K = J + 8;
				const int32 Len = Lower.Mid(K, 4) == TEXT("left") ? 4 : Lower.Mid(K, 5) == TEXT("right") ? 5 : 0;
				if (Len == 0 || Lower.Mid(K + Len, 5) != TEXT(" side")) continue;
				Text = Text.Left(K) + SwapLeftRight(Text.Mid(K, Len)) + Text.Mid(K + Len);
				return true;
			}
			return false;
		}
	}

	// lib.mjs: TAG = /\s*\[(variants|mirror|generated)(?::\s*([^\]]*?))?\s*\]/gi
	FTags ParseTags(const FString& Description)
	{
		static const TCHAR* Keys[] = { TEXT("variants"), TEXT("mirror"), TEXT("generated") };
		FTags Tags;
		FString Text;
		int32 Pos = 0;
		while (Pos < Description.Len())
		{
			const int32 Open = Description.Find(TEXT("["), ESearchCase::CaseSensitive, ESearchDir::FromStart, Pos);
			if (Open == INDEX_NONE)
			{
				break;
			}
			const int32 Close = Description.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Open + 1);
			if (Close == INDEX_NONE)
			{
				break;
			}
			const FString Inner = Description.Mid(Open + 1, Close - Open - 1);
			bool bMatched = false;
			for (int32 K = 0; K < UE_ARRAY_COUNT(Keys) && !bMatched; ++K)
			{
				const FString Key = Keys[K];
				if (!Inner.StartsWith(Key, ESearchCase::IgnoreCase))
				{
					continue;
				}
				const FString Rest = Inner.Mid(Key.Len());
				FString Value;
				if (Rest.StartsWith(TEXT(":")))
				{
					Value = Rest.Mid(1).TrimStartAndEnd();
				}
				else if (!Rest.TrimStartAndEnd().IsEmpty())
				{
					continue; // e.g. "[variantsX]" or "[mirror foo]": not a tag
				}
				bMatched = true;
				(K == 0 ? Tags.Variants : K == 1 ? Tags.Mirror : Tags.Generated) = Value;
			}
			if (bMatched)
			{
				// The regex also swallows the whitespace before the tag.
				int32 KeepEnd = Open;
				while (KeepEnd > Pos && FChar::IsWhitespace(Description[KeepEnd - 1]))
				{
					--KeepEnd;
				}
				Text += Description.Mid(Pos, KeepEnd - Pos);
			}
			else
			{
				Text += Description.Mid(Pos, Close + 1 - Pos);
			}
			Pos = Close + 1;
		}
		Text += Description.Mid(Pos);
		Tags.Text = Text.TrimStartAndEnd();
		return Tags;
	}

	// lib.mjs plan(), [variants] part. FLOW_END = / ([LR])-([LR])$/i
	FVariantsPlan PlanVariants(const FString& Name, const FString& TagValue, const FRows& Rows)
	{
		FVariantsPlan Plan;
		const int32 N = Name.Len();
		if (N < 4 || Name[N - 4] != ' ' || !IsSide(Name[N - 3]) || Name[N - 2] != '-' || !IsSide(Name[N - 1]))
		{
			Plan.Error = FString::Printf(TEXT("\"%s\": [variants] needs a name ending in \" R-R\", \" L-R\", \" R-L\" or \" L-L\""), *Name);
			return Plan;
		}
		const TCHAR A = Name[N - 3], B = Name[N - 1];
		Plan.SourceCode = Name.Right(3);
		const FString Base = Name.Left(N - 4);

		// Words: split on whitespace and commas.
		TArray<FString> Words;
		FString Normalised = TagValue.ToLower().Replace(TEXT(","), TEXT(" ")).Replace(TEXT("\t"), TEXT(" "))
			.Replace(TEXT("\r"), TEXT(" ")).Replace(TEXT("\n"), TEXT(" "));
		Normalised.ParseIntoArray(Words, TEXT(" "), true);
		TArray<FString> Bad;
		bool bIn = false, bOut = false;
		for (const FString& W : Words)
		{
			if (W == TEXT("in")) bIn = true;
			else if (W == TEXT("out")) bOut = true;
			else if (W == TEXT("flow")) bIn = bOut = true;
			else Bad.Add(W);
		}
		if (Bad.Num() > 0)
		{
			Plan.Error = FString::Printf(TEXT("\"%s\": unknown word(s) in [variants: %s]: %s (use in, out, or flow)"),
				*Name, *TagValue, *FString::Join(Bad, TEXT(", ")));
			return Plan;
		}
		if (Words.Num() == 0)
		{
			if (Rows.bKnown)
			{
				bIn = Rows.bSplitters;
				bOut = Rows.bMergers;
			}
			else
			{
				bIn = bOut = true;
				Plan.bAssumedSides = true;
			}
		}
		if (Rows.bKnown)
		{
			if (bIn && !Rows.bSplitters)
			{
				Plan.Error = FString::Printf(TEXT("\"%s\": [variants: %s] asks to flip the input side, but it has no splitter rows"), *Name, *TagValue);
				return Plan;
			}
			if (bOut && !Rows.bMergers)
			{
				Plan.Error = FString::Printf(TEXT("\"%s\": [variants: %s] asks to flip the output side, but it has no merger rows"), *Name, *TagValue);
				return Plan;
			}
		}
		if (!bIn && !bOut)
		{
			Plan.Error = FString::Printf(TEXT("\"%s\": [variants] found no splitter or merger rows to flip"), *Name);
			return Plan;
		}

		// Same order as lib.mjs: (in kept, out flipped), (in flipped, out kept), (both flipped).
		for (const bool bFlipIn : { false, true })
		{
			for (const bool bFlipOut : { false, true })
			{
				if (!bFlipIn && !bFlipOut)
				{
					continue;
				}
				FString Code;
				Code.AppendChar(bFlipIn ? SwapSide(A) : A);
				Code.AppendChar('-');
				Code.AppendChar(bFlipOut ? SwapSide(B) : B);
				const FString Target = Base + TEXT(" ") + Code;
				if ((bFlipIn && !bIn) || (bFlipOut && !bOut))
				{
					Plan.NotRequested.Add(Target);
					continue;
				}
				Plan.Copies.Add({ Target, Code, bFlipIn, bFlipOut });
			}
		}
		return Plan;
	}

	FString DescribeCopy(const FString& SourceText, const FPlannedCopy& Copy, const FString& SourceCode,
		const FString& Fingerprint, TArray<FString>& OutWarnings)
	{
		FString T = SourceText;
		if (Copy.bFlipIn && !FlipSidePhrase(T, TEXT("input")))
		{
			OutWarnings.Add(TEXT("description has no \"input on the left/right side\" to change"));
		}
		if (Copy.bFlipOut && !FlipSidePhrase(T, TEXT("output")))
		{
			OutWarnings.Add(TEXT("description has no \"outputs on the left/right side\" to change"));
		}
		return FString::Printf(TEXT("%s\r\n\r\n[generated: from %s #%s]"), *T, *SourceCode, *Fingerprint).TrimStartAndEnd();
	}
}
