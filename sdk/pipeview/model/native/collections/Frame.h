#pragma once
#include <vector>
struct Frame;
extern "C" {
void PVPanel(Frame*, double, double, double, double, double, int);
void PVControl(Frame*, int, double, double, double, double, int);
void PVLabel(Frame*, int, double, double, double, int, int, int);
void PVRegion(Frame*, int, double, double, double, double);
int app_ReportInput(unsigned long, Frame*, int, int, const std::vector<int>*, int) noexcept;
void PVFocus(Frame*, int);
int PVInvoke(Frame*, int);
void PVScroll(Frame*, int, int);
int layout_report(unsigned long, Frame*, double, double, int) noexcept;
}

extern "C" {
int PVScale(int, int, int);
int PVDifference(int, int);
int KitFloorRatio(int, int);
int KitLeadingOffset(int, int);
int PVMatchesFilter(Frame*, int);
int PVMatchesQuery(Frame*, int);
int PVPriority(Frame*, int);
int PVIntern(Frame*, int, int);
void PVAppend(Frame*, int, int, int);
void PVCandidate(Frame*, int, int);
int PVHit(Frame*, int, int, int);
void PVPreview(Frame*, int, int);
void PVHorizontal(Frame*, int);
void PVClip(Frame*, int, int, int, int);
void PVGridBand(Frame*, int, int, int, int, int, int);
void PVGrid(Frame*, int, int, int, int, int, int);
void PVOffset(Frame*, int, int);
void PVCard(Frame*, int, int, int, int, int, int, int);
int pv_Selection(unsigned long, Frame*, int, int, int, int, int) noexcept;
int pv_Pointer(unsigned long, Frame*, int, int, int, int, int, int, int, int, int, int, int, int) noexcept;
int pv_Activity(unsigned long, Frame*, int, int, int) noexcept;
int kit_GridViewport(unsigned long, Frame*, int, int, int, int, int, int, int, int, int) noexcept;
}
