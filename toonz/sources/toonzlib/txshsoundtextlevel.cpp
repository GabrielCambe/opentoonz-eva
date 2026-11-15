

#include "toonz/txshsoundtextlevel.h"
#include "toonz/txshleveltypes.h"
#include "tstream.h"

#include <QStringList>

//-----------------------------------------------------------------------------

DEFINE_CLASS_CODE(TXshSoundTextLevel, 54)

PERSIST_IDENTIFIER(TXshSoundTextLevel, "soundTextLevel")

//=============================================================================

TXshSoundTextLevel::TXshSoundTextLevel(std::wstring name)
    : TXshLevel(m_classCode, name), m_framesText() {}

//-----------------------------------------------------------------------------

TXshSoundTextLevel::~TXshSoundTextLevel() {}

//-----------------------------------------------------------------------------

TXshSoundTextLevel *TXshSoundTextLevel::clone() const {
  TXshSoundTextLevel *sound = new TXshSoundTextLevel(m_name);
  sound->m_framesText       = m_framesText;
  sound->m_framesColorId    = m_framesColorId;
  return sound;
}

//-----------------------------------------------------------------------------

void TXshSoundTextLevel::setFrameText(int frameIndex, QString text) {
  while (frameIndex >= m_framesText.size()) {
    m_framesText.append(QString(" "));
  }
  m_framesText.replace(frameIndex, text);
}

//-----------------------------------------------------------------------------

QString TXshSoundTextLevel::getFrameText(int frameIndex) const {
  if (frameIndex >= m_framesText.size()) return QString();
  return m_framesText[frameIndex];
}

//-----------------------------------------------------------------------------

void TXshSoundTextLevel::setFrameColorId(int frameIndex, int colorId) {
  if (frameIndex < 0) return;
  while (frameIndex >= m_framesColorId.size()) {
    m_framesColorId.append(-1);
  }
  m_framesColorId.replace(frameIndex, colorId);
}

//-----------------------------------------------------------------------------

int TXshSoundTextLevel::getFrameColorId(int frameIndex) const {
  if (frameIndex < 0 || frameIndex >= m_framesColorId.size()) return -1;
  return m_framesColorId[frameIndex];
}

//-----------------------------------------------------------------------------

void TXshSoundTextLevel::loadData(TIStream &is) {
  is >> m_name;
  setName(m_name);
  std::string tagName;
  int type = UNKNOWN_XSHLEVEL;
  while (is.matchTag(tagName)) {
    if (tagName == "type") {
      std::string v;
      is >> v;
      if (v == "textSound") type = SND_TXT_XSHLEVEL;
      is.matchEndTag();
    } else if (tagName == "frame") {
      std::wstring text;
      is >> text;
      m_framesText.push_back(QString::fromStdWString(text));
      is.matchEndTag();
    } else if (tagName == "frameColors") {
      // absent in scenes saved before note colors existed, and in scenes where
      // no note is colored: every note then defaults to "no color"
      QString colorIdsStr;
      is >> colorIdsStr;
      m_framesColorId.clear();
      for (const QString &colorId :
           colorIdsStr.split(" ", Qt::SkipEmptyParts))
        m_framesColorId.append(colorId.toInt());
      is.matchEndTag();
    } else
      throw TException("unexpected tag " + tagName);
  }
  setType(type);
}

//-----------------------------------------------------------------------------

void TXshSoundTextLevel::saveData(TOStream &os) {
  os << m_name;
  int i;
  for (i = 0; i < m_framesText.size(); i++) {
    os.openChild("frame");
    os << m_framesText[i];
    os.closeChild();
  }
  // written only when at least one note is colored, so scenes that do not use
  // note colors keep exactly the format they had before this feature
  bool hasColor = false;
  for (i = 0; i < m_framesColorId.size(); i++) {
    if (m_framesColorId[i] >= 0) {
      hasColor = true;
      break;
    }
  }
  if (hasColor) {
    QStringList colorIds;
    for (i = 0; i < m_framesColorId.size(); i++)
      colorIds.append(QString::number(m_framesColorId[i]));
    os.child("frameColors") << colorIds.join(" ");
  }

  os.child("type") << L"textSound";
}
