#pragma once

struct KitCanvas;
extern "C" {
int KitFloorRatio(int value, int pitch);
int KitLeadingOffset(int value, int pitch);
void KitBox(KitCanvas *, double x, double y, double width, double height, double radius, int ink, double opacity);
void KitLine(KitCanvas *, double x, double y, double right, double bottom, double weight, int ink);
void KitText(KitCanvas *, int slot, double left, double right, int ink, int bold);
int KitMetric(KitCanvas *, int row, int column);
void KitVisit(KitCanvas *, int row, int column, int left, int top, int width, int height);
void KitEmit(KitCanvas *, int row, int kind);

int kit_MatrixGrid(unsigned long, KitCanvas *, int, int, int, int, int, int, int, int) noexcept;
int kit_StatusCell(unsigned long, KitCanvas *, int, int, int) noexcept;
int kit_TreeGrid(unsigned long, KitCanvas *, double, double, int, int, int, int, int) noexcept;
int kit_Heatmap(unsigned long, KitCanvas *, double, double, double) noexcept;
int kit_LogViewer(unsigned long, KitCanvas *, double, double, double, int, int) noexcept;
int kit_DiffViewer(unsigned long, KitCanvas *, int, int) noexcept;
}

extern "C" {
void KitCaption(KitCanvas*, int, double, double, double, int, int, int, int);
int kit_Control(unsigned long, KitCanvas*, double, double, int, int, int, int) noexcept;
}

extern "C" {
void KitGradient(KitCanvas*, double, double, double, double, double, int, int, int, int, int);
void KitMark(KitCanvas*, int, int, int, int, int);
int kit_Panel(unsigned long, KitCanvas*, double, double, double, int) noexcept;
int kit_GridBand(unsigned long, KitCanvas*, double, double, int, int, int, int, int, int) noexcept;
}
extern "C" int kit_SummaryCard(unsigned long, KitCanvas*, double, double, int, int) noexcept;
