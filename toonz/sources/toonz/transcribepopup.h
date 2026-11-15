#pragma once

#ifndef TRANSCRIBEPOPUP_H
#define TRANSCRIBEPOPUP_H

#include "toonzqt/dvdialog.h"

#include <vector>

// Forward declarations
class QComboBox;
class QLabel;
class QPushButton;
class QShowEvent;

namespace DVGui {
class FileField;
}

//=============================================================================
// TranscribePopup
//-----------------------------------------------------------------------------

class TranscribePopup final : public DVGui::Dialog {
  Q_OBJECT

  QLabel *m_columnsLabel;
  QComboBox *m_language;
  QComboBox *m_granularity;
  DVGui::FileField *m_modelFile;
  QPushButton *m_transcribeButton;

  //! Sound columns the popup was opened on
  std::vector<int> m_columns;

public:
  TranscribePopup();

protected:
  void showEvent(QShowEvent *event) override;

public slots:
  void onTranscribeButton();
};

#endif  // TRANSCRIBEPOPUP_H
