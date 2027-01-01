#pragma once

#include "district_map.h"

/* Composes the Republic's hierarchy from whole SVG land pieces. */
bool completeRepublicMap(QMap<QString, DistrictBoundary>& boundaries,
                         const QMap<QString, DistrictHierarchyEntry>& hierarchy,
                         const QMap<QString, QPointF>& positions);
