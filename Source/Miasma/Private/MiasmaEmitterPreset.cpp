// Miasma EmitterPreset.cpp
#include "MiasmaEmitterPreset.h"
#include "MiasmaProjectSettings.h"

const UMiasmaEmitterPreset* Miasma::GetDefaultEmitterPreset()
{
	const UMiasmaProjectSettings* Settings = GetDefault<UMiasmaProjectSettings>();
	// After the first call this returns the already-loaded object; no load happens.
	return Settings ? Settings->DefaultEmitterPreset.LoadSynchronous() : nullptr;
}