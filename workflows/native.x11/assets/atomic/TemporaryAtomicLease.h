// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#define AtomicFailure (-1)
extern "C" int AtomicAcquire(char *name);
extern "C" int AtomicClose(int handle);
extern "C" int AtomicNameLength(const char *name);
extern "C" long AtomicWrite(int handle, const void *bytes, unsigned long size);
extern "C" int AtomicRemove(const char *name);
extern "C" int AtomicObserve(int handle);
extern "C" void AtomicCaptureStatus(int status, int nativeCode);
extern "C" int AtomicExtraAcquire();
extern "C" int AtomicExtraClose(int handle);
