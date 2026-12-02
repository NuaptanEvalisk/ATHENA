// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#pragma once
#include <QString>
#include <functional>

class QWidget;
using QTMShareFinished= std::function<void(QString)>;
using QTMShareExport= std::function<void(const QString&, QTMShareFinished)>;

void qtm_share_existing_file (QWidget* parent, const QString& path);
void qtm_share_export (QWidget* parent, const QString& filename, QTMShareExport write);
