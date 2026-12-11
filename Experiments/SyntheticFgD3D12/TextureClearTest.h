#pragma once
#include "PrivateInputStorage.h"

// Standalone rendering test using the same owned pair as the allocation test.
bool RunTextureClearTest(ID3D12Device& device,
    const SyntheticFgD3D12::PrivateInputStorage& storage);
