// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#pragma once
#include "Document/Convert/Generic/conversion_options.hpp"
#include <functional>

class QFormLayout;
class QCheckBox;
class QComboBox;
class QString;

struct QTMPdfControls {
  QCheckBox* cover;
  QComboBox* background;
  QComboBox* version;
};
QTMPdfControls qtm_pdf_controls (QFormLayout* form, bool persist);
void qtm_pdf_export_dialog (const QString& name,
  std::function<void (std::string, bool, conversion_options)> submit);
