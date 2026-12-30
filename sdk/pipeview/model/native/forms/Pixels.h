// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Pixels;
extern "C" {
int PVQuotient(int, int);
double PVByte(int, int);
int PVTruncate(double);
int PVCeil(double);
int PVRound(double);
double PVRoot(double);
double PVHypot(double, double);
double PVRatio(double, double);
int PVRead(Pixels*, int, int);
void PVStore(Pixels*, int, int, int, int);
void PVWrite(Pixels*, int, int, int);
int PVMix(Pixels*, int, int, int);
int PVSpan(Pixels*, int, int, int, double, int, int, int, int, double);
int PVLine(Pixels*, double, double, double, double, double, int, double, int, int, int);
void PVComposite(Pixels*, int, int, int, double);
int PVMetric(Pixels*, int, int);
double PVAdvance(Pixels*, int);
double PVCoverage(Pixels*, int, int, int);
int PVGlyph(Pixels*, int, int, int, int);

int pv_Blend(unsigned long, int, int, int) noexcept;
int pv_Composite(unsigned long, Pixels*, int, int, int, double, int, int, int, int) noexcept;
int PVBand(Pixels*, int, int, int, int, double, int, int, int, int, int, double, int, int, int, int);
int pv_Band(unsigned long, Pixels*, int, int, int, int, double, int, int, int, int, int, double, int, int, int, int) noexcept;
int pv_Fill(unsigned long, Pixels*, int, int, int, int, double, int, int, int, int, int, double, int, int, int, int) noexcept;
int pv_Glyph(unsigned long, Pixels*, int, int, int, int) noexcept;
int pv_Line(unsigned long, Pixels*, double, double, double, double, double, int, double, int, int, int) noexcept;
int pv_Span(unsigned long, Pixels*, int, int, int, double, int, int, int, int, double) noexcept;
int pv_Stroke(unsigned long, Pixels*, double, double, double, double, double, int, double) noexcept;
int pv_Text(unsigned long, Pixels*, double, double, double, double, int, int) noexcept;
}
