// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct ProofHandle;
using ProofHandleAlias = ProofHandle;
enum ProofChannel { ProofLeft, ProofRight, ProofCenter };
enum ProofState { ProofOffline, ProofOnline };
enum ProofStatus : long { ProofFault = -1000001004, ProofUnderflow = -2147483649L };
enum ProofFlags : unsigned { ProofLimit = 2147483647U, ProofOverflow = 2147483648U };

extern "C" {
void ProofLock();
void ProofUnlock();
ProofHandle* ProofOpen(int mode);
int ProofRead(ProofHandle* handle);
ProofState ProofConnected(ProofHandle* handle);
short ProofSample(ProofHandle* handle, ProofChannel channel);
int ProofClose(ProofHandle* handle);
}
