#pragma once
#include <QStringList>

// Regression-only subprocess. Emits marker coordinates and compositor times,
// never screenshots. The supplied monitor column must be covered by the fixture.
int runDesktopCompositionProbe(const QStringList &arguments);
