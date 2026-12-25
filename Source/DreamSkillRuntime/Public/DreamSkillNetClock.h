// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/** Optional owner-side startup handshake. Real time bounds transport age even if the game
 * clock stalls. Only elapsed game time advances a received server sample. */
struct FDreamSkillNetClock
{
	/** Returns a new nonce, or zero until a reply arrives or the previous probe times out. */
	uint32 Request(FGuid Session, double Real)
	{
		if (!Session.IsValid() || (Session == Owner && Real - SentAt < .5)) { return 0; }
		if (Owner != Session) { bReady = false; }
		Owner = Session;
		SentAt = Real;
		bWaiting = true;
		if (++Nonce == 0) { ++Nonce; }
		return Nonce;
	}

	bool Receive(FGuid Session, uint32 Serial, int64 Server, int64 Local, double Real)
	{
		const double Rtt = Real - SentAt;
		if (!bWaiting || Session != Owner || Serial != Nonce || Server < 0 || Rtt < 0. || Rtt > .45) { return false; }
		bWaiting = false;
		bReady = true;
		ReceivedAt = Real;
		LocalMs = Local;
		// Startup hitches and asymmetric transport make half-RTT uncertain. A short
		// forward bias keeps headroom inside the server's unchanged future bound.
		ServerMs = Server + FMath::Min<int64>(30, FMath::RoundToInt64(Rtt * 500.));
		return true;
	}

	bool Ready(int64 Local, double Real) const
	{
		return bReady && !bWaiting && Real >= ReceivedAt && Real - ReceivedAt <= .064 && Local >= LocalMs && Local - LocalMs <= 64;
	}

	int64 Estimate(int64 Local, int64 Snapshot, int64 SnapshotLocal, TOptional<int64> Synced) const
	{
		const bool bUseSample = bReady && ServerMs >= Snapshot;
		const int64 Base = bUseSample ? ServerMs + (Local - LocalMs) : Snapshot + (Local - SnapshotLocal);
		// GameState can replicate later than the owning actor. Ignore an uncorrected
		// clock and don't replace a fresh direct response with startup interpolation.
		if ((bUseSample && Local - LocalMs <= 250) || !Synced.IsSet()
			|| Synced.GetValue() < Base - 100 || Synced.GetValue() > Base + 100) { return Base; }
		return Synced.GetValue();
	}

private:
	FGuid Owner;
	uint32 Nonce = 0;
	double SentAt = 0., ReceivedAt = 0.;
	int64 ServerMs = 0, LocalMs = 0;
	bool bWaiting = false, bReady = false;
};
