

#include "transcribepopup.h"

// Tnz6 includes
#include "tapp.h"
#include "menubarcommandids.h"
#include "soundtranscriber.h"

// TnzQt includes
#include "toonzqt/filefield.h"
#include "toonzqt/menubarcommand.h"

// TnzLib includes
#include "toonz/txsheet.h"
#include "toonz/txsheethandle.h"
#include "toonz/tstageobject.h"

// TnzCore includes
#include "tenv.h"

// Qt includes
#include <QComboBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QTimer>

#include <algorithm>

TEnv::StringVar TranscribeLanguage("TranscribeLanguage", "auto");
TEnv::IntVar TranscribeSplit("TranscribeSplit", 0);

//=============================================================================
/*! \class TranscribePopup
                \brief The TranscribePopup class provides a modal dialog to
   turn the speech of the selected sound columns into note levels.

                Inherits \b Dialog.
*/
//-----------------------------------------------------------------------------

TranscribePopup::TranscribePopup()
    : Dialog(TApp::instance()->getMainWindow(), true, true, "TranscribePopup") {
  setWindowTitle(tr("Transcribe Sound Column to Note Level"));

  m_columnsLabel     = new QLabel(this);
  m_language         = new QComboBox(this);
  m_granularity      = new QComboBox(this);
  m_modelFile        = new DVGui::FileField(this, QString(""));
  m_transcribeButton = new QPushButton(tr("Transcribe"), this);

  m_language->setEditable(true);
  m_language->addItem(tr("Auto Detect"), "auto");
  m_language->addItem(tr("English"), "en");
  m_language->addItem(tr("Portuguese"), "pt");
  m_language->addItem(tr("Spanish"), "es");
  m_language->addItem(tr("French"), "fr");
  m_language->addItem(tr("German"), "de");
  m_language->addItem(tr("Italian"), "it");
  m_language->addItem(tr("Japanese"), "ja");
  m_language->addItem(tr("Chinese"), "zh");
  m_language->addItem(tr("Korean"), "ko");
  m_language->addItem(tr("Russian"), "ru");
  m_language->setToolTip(
      tr("Any other language can be typed as its two-letter code."));

  m_granularity->addItem(tr("Phrases"), (int)TranscriptSplit::Phrases);
  m_granularity->addItem(tr("Short Phrases"),
                         (int)TranscriptSplit::ShortPhrases);
  m_granularity->addItem(tr("Words"), (int)TranscriptSplit::Words);
  m_granularity->setToolTip(tr("How much text each note holds."));

  m_modelFile->setFileMode(QFileDialog::ExistingFile);
  m_modelFile->setFilters(QStringList() << "bin");
  m_modelFile->setMinimumWidth(320);
  m_modelFile->setToolTip(
      tr("Leave empty to use the model file set in Preferences."));

  //--- Layout
  QGridLayout *lay = new QGridLayout();
  lay->setContentsMargins(10, 10, 10, 10);
  lay->setHorizontalSpacing(8);
  lay->setVerticalSpacing(8);
  {
    lay->addWidget(new QLabel(tr("Audio Source:"), this), 0, 0,
                   Qt::AlignRight | Qt::AlignVCenter);
    lay->addWidget(m_columnsLabel, 0, 1);
    lay->addWidget(new QLabel(tr("Language:"), this), 1, 0,
                   Qt::AlignRight | Qt::AlignVCenter);
    lay->addWidget(m_language, 1, 1, Qt::AlignLeft);
    lay->addWidget(new QLabel(tr("Split Into:"), this), 2, 0,
                   Qt::AlignRight | Qt::AlignVCenter);
    lay->addWidget(m_granularity, 2, 1, Qt::AlignLeft);
    lay->addWidget(new QLabel(tr("Model File:"), this), 3, 0,
                   Qt::AlignRight | Qt::AlignVCenter);
    lay->addWidget(m_modelFile, 3, 1);
  }
  lay->setColumnStretch(1, 1);
  m_topLayout->addLayout(lay);

  m_buttonLayout->addStretch();
  m_buttonLayout->addWidget(m_transcribeButton);

  //---- Signal-slot connections
  connect(m_transcribeButton, &QPushButton::clicked, this,
          &TranscribePopup::onTranscribeButton);
}

//-----------------------------------------------------------------------------

void TranscribePopup::showEvent(QShowEvent *event) {
  m_columns = SoundTranscriber::selectedSoundColumns();
  if (m_columns.empty()) {
    DVGui::warning(tr("Please select a sound column holding audio."));
    QTimer::singleShot(0, this, &TranscribePopup::hide);
    return;
  }

  TXsheet *xsh = TApp::instance()->getCurrentXsheet()->getXsheet();
  QStringList names;
  for (int c : m_columns)
    names << QString::fromStdString(
        xsh->getStageObject(TStageObjectId::ColumnId(c))->getName());
  m_columnsLabel->setText(names.join(", "));

  QString language = QString::fromStdString(TranscribeLanguage.getValue());
  int index        = m_language->findData(language);
  if (index >= 0)
    m_language->setCurrentIndex(index);
  else
    m_language->setEditText(language);

  index = m_granularity->findData((int)TranscribeSplit);
  m_granularity->setCurrentIndex(std::max(index, 0));

  Dialog::showEvent(event);
}

//-----------------------------------------------------------------------------

void TranscribePopup::onTranscribeButton() {
  TranscribeOptions options;

  // A listed language is picked by its name, anything else is taken as typed
  QString typed = m_language->currentText().trimmed();
  int index     = m_language->findText(typed);
  options.m_language =
      index >= 0 ? m_language->itemData(index).toString() : typed.toLower();
  if (options.m_language.isEmpty()) options.m_language = "auto";

  options.m_split     = (TranscriptSplit)m_granularity->currentData().toInt();
  options.m_modelPath = m_modelFile->getPath();

  TranscribeLanguage = options.m_language.toStdString();
  TranscribeSplit    = (int)options.m_split;

  std::vector<int> columns = m_columns;
  hide();

  SoundTranscriber *transcriber =
      new SoundTranscriber(TApp::instance()->getMainWindow());
  transcriber->start(columns, options);
}

//-----------------------------------------------------------------------------

OpenPopupCommandHandler<TranscribePopup> openTranscribePopup(
    MI_TranscribeSoundColumn);
