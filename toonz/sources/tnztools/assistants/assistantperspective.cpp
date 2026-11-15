

// TnzTools includes
#include <tools/assistant.h>
#include <tools/assistants/guidelineline.h>

#include "assistantline.h"
#include "assistantvanishingpoint.h"

// TnzCore includes
#include <tgl.h>

// Qt includes
#include <QColor>

namespace {

const int maxDivisions = 100;
// how close to a division line, in cells, a stroke has to start to snap to it
const double divisionSnapRange = 0.15;
// how close to horizontal or vertical a parallel axis has to be dragged to
// snap to it
const double straightSnapAngle = 3 * M_PI / 180;

//*****************************************************************************************
//    TPerspectiveQuad implementation
//*****************************************************************************************

//! Maps the unit square onto a quad the way a perspective view maps a
//! rectangle, so equal steps in (u, v) are equal steps on the real surface
class TPerspectiveQuad {
  double m_a, m_b, m_c, m_d, m_e, m_f, m_g, m_h;
  bool m_valid;

public:
  // corners go around the quad: (0, 0), (1, 0), (1, 1), (0, 1)
  TPerspectiveQuad(const TPointD &p0, const TPointD &p1, const TPointD &p2,
                   const TPointD &p3)
      : m_a(), m_b(), m_c(), m_d(), m_e(), m_f(), m_g(), m_h(), m_valid() {
    TPointD d1 = p1 - p2;
    TPointD d2 = p3 - p2;
    TPointD s  = p0 - p1 + p2 - p3;
    double det = d1.x * d2.y - d2.x * d1.y;
    if (!(fabs(det) > TConsts::epsilon)) return;
    m_g = (s.x * d2.y - d2.x * s.y) / det;
    m_h = (d1.x * s.y - s.x * d1.y) / det;
    m_a = p1.x - p0.x + m_g * p1.x;
    m_b = p3.x - p0.x + m_h * p3.x;
    m_c = p0.x;
    m_d = p1.y - p0.y + m_g * p1.y;
    m_e = p3.y - p0.y + m_h * p3.y;
    m_f = p0.y;
    // the whole quad has to be on the visible side of the horizon
    m_valid = m_g + 1 > TConsts::epsilon && m_h + 1 > TConsts::epsilon &&
              m_g + m_h + 1 > TConsts::epsilon;
  }

  bool isValid() const { return m_valid; }

  TPointD point(double u, double v) const {
    double k = 1 / (m_g * u + m_h * v + 1);
    return TPointD((m_a * u + m_b * v + m_c) * k,
                   (m_d * u + m_e * v + m_f) * k);
  }

  bool unproject(const TPointD &p, double &u, double &v) const {
    double a = m_a - m_g * p.x, b = m_b - m_h * p.x;
    double d = m_d - m_g * p.y, e = m_e - m_h * p.y;
    double det = a * e - b * d;
    if (!(fabs(det) > TConsts::epsilon)) return false;
    u = ((p.x - m_c) * e - b * (p.y - m_f)) / det;
    v = (a * (p.y - m_f) - (p.x - m_c) * d) / det;
    return m_g * u + m_h * v + 1 > TConsts::epsilon;
  }
};

//*****************************************************************************************
//    TGuidelineDivision implementation
//*****************************************************************************************

//! A division line of a face. It pulls the stroke onto itself, but is weighted
//! as if it passed through the stroke start, so starting a few pixels off the
//! line does not make a guideline of another direction the better fit
class TGuidelineDivision final : public TGuidelineLine {
  const TPointD m_offset;

public:
  TGuidelineDivision(bool enabled, double magnetism, const TPixelD &color,
                     const TPointD &p0, const TPointD &p1,
                     const TPointD &position)
      : TGuidelineLine(enabled, magnetism, color, p0, p1)
      , m_offset(position - TGuidelineLine::nearestPoint(position)) {}

  TPointD nearestPoint(const TPointD &point) const override {
    return TGuidelineLine::nearestPoint(point - m_offset) + m_offset;
  }
};

//*****************************************************************************************
//    perspective data shared between the assistants below
//*****************************************************************************************

//! Where an axis of a perspective converges. An axis that does not converge is
//! parallel, and then the position holds its direction instead
struct TVanishingPoint {
  TPointD position;
  bool visible;

  TVanishingPoint() : visible() {}
  explicit TVanishingPoint(const TAssistantPoint &point)
      : position(point.position), visible(point.visible) {}

  TPointD directionFrom(const TPointD &p) const {
    return visible ? position - p : position;
  }
};

//! A face on one of the planes of a perspective, split into equal parts
struct TPerspectiveFace {
  TPointD a, b;      // opposite corners
  int axisA, axisB;  // the axes of its plane: 0, 1, 2 for X, Y, Z
  int divisionsA, divisionsB;
  double magnetism;
};

//*****************************************************************************************
//    axis colors
//*****************************************************************************************

//! X, Y, Z get the red, green, blue that 3D software usually gives them
TPixelD axisColor(int axis, const TPixelD &base) {
  static const TPixelD colors[3] = {TPixelD(0.9, 0.15, 0.15),
                                    TPixelD(0.15, 0.65, 0.15),
                                    TPixelD(0.2, 0.4, 1.0)};

  TPixelD color = colors[axis];
  color.m       = base.m;  // keep the layer's opacity
  return color;
}

//! Makes the assistant drawing in its scope use the color of an axis
class TAxisColorScope {
  TPixelD m_previous;

public:
  TAxisColorScope(bool enabled, int axis)
      : m_previous(TAssistantBase::colorBase) {
    if (enabled) TAssistantBase::colorBase = axisColor(axis, m_previous);
  }
  ~TAxisColorScope() { TAssistantBase::colorBase = m_previous; }
};

}  // namespace

//*****************************************************************************************
//    TAssistantPerspective implementation
//*****************************************************************************************

class TAssistantPerspective final : public TAssistant {
  Q_DECLARE_TR_FUNCTIONS(TAssistantPerspective)
public:
  const TStringId m_idParallelX;
  const TStringId m_idParallelY;
  const TStringId m_idParallelZ;
  const TStringId m_idGridXY;
  const TStringId m_idGridYZ;
  const TStringId m_idGridZX;
  const TStringId m_idShowBox;
  const TStringId m_idAxisColors{"axisColors"};
  const TStringId m_idSnapStraight{"snapStraight"};

protected:
  TAssistantPoint &m_o;
  TAssistantPoint &m_x;
  TAssistantPoint &m_y;
  TAssistantPoint &m_z;
  TAssistantPoint &m_xy;
  TAssistantPoint &m_yz;
  TAssistantPoint &m_zx;
  TAssistantPoint &m_vx;
  TAssistantPoint &m_vy;
  TAssistantPoint &m_vz;

  // the faces of the dividers that follow this perspective, as of the last
  // onLink
  mutable std::vector<TPerspectiveFace> m_faces;

  void onLink(const TMetaObjectListCW &objects) const override;

public:
  TAssistantPerspective(TMetaObject &object):
    TAssistant(object),
    m_idParallelX("parallelX"),
    m_idParallelY("parallelY"),
    m_idParallelZ("parallelZ"),
    m_idGridXY("gridXY"),
    m_idGridYZ("gridYZ"),
    m_idGridZX("gridZX"),
    m_idShowBox("showBox"),
    m_o    ( addPoint("o",     TAssistantPoint::CircleCross)                          ),
    m_x    ( addPoint("x",     TAssistantPoint::CircleFill,       TPointD(  50,  0 )) ),
    m_y    ( addPoint("y",     TAssistantPoint::CircleFill,       TPointD(   0, 50 )) ),
    m_z    ( addPoint("z",     TAssistantPoint::CircleFill,       TPointD(  25, 25 )) ),
    m_xy   ( addPoint("xy",    TAssistantPoint::Circle,           TPointD(  50, 50 )) ),
    m_yz   ( addPoint("yz",    TAssistantPoint::Circle,           TPointD(  25, 25 )) ),
    m_zx   ( addPoint("zx",    TAssistantPoint::Circle,           TPointD(  75, 25 )) ),
    m_vx   ( addPoint("vx",    TAssistantPoint::Circle)                               ),
    m_vy   ( addPoint("vy",    TAssistantPoint::Circle)                               ),
    m_vz   ( addPoint("vz",    TAssistantPoint::Circle)                               )
  {
    addProperty( new TBoolProperty(m_idParallelX.str(), getParallelX()) );
    addProperty( new TBoolProperty(m_idParallelY.str(), getParallelY()) );
    addProperty( new TBoolProperty(m_idParallelZ.str(), getParallelZ()) );
    addProperty( new TBoolProperty(m_idGridXY.str(), getGridXY()) );
    addProperty( new TBoolProperty(m_idGridYZ.str(), getGridYZ()) );
    addProperty( new TBoolProperty(m_idGridZX.str(), getGridZX()) );
    addProperty( new TBoolProperty(m_idShowBox.str(), getShowBox()) );
    addProperty(new TBoolProperty(m_idAxisColors.str(), getAxisColors()));
    addProperty(new TBoolProperty(m_idSnapStraight.str(), getSnapStraight()));

    // mark the toggles with the colors of the axes they act on
    setIndicatorColors(m_idParallelX, 0, -1);
    setIndicatorColors(m_idParallelY, 1, -1);
    setIndicatorColors(m_idParallelZ, 2, -1);
    setIndicatorColors(m_idGridXY, 0, 1);
    setIndicatorColors(m_idGridYZ, 1, 2);
    setIndicatorColors(m_idGridZX, 2, 0);
  }


  static QString getLocalName()
    { return tr("Perspective"); }


  void updateTranslation() const override {
    TAssistant::updateTranslation();
    setTranslation(m_idParallelX, tr("Parallel X"));
    setTranslation(m_idParallelY, tr("Parallel Y"));
    setTranslation(m_idParallelZ, tr("Parallel Z"));
    setTranslation(m_idGridXY, tr("Grid XY"));
    setTranslation(m_idGridYZ, tr("Grid YZ"));
    setTranslation(m_idGridZX, tr("Grid ZX"));
    setTranslation(m_idShowBox, tr("Show Box"));
    setTranslation(m_idAxisColors, tr("Axis Colors"));
    setTranslation(m_idSnapStraight, tr("Snap Straight"));
  }


  inline bool getParallelX() const
    { return data()[m_idParallelX].getBool(); }
  inline bool getParallelY() const
    { return data()[m_idParallelY].getBool(); }
  inline bool getParallelZ() const
    { return data()[m_idParallelZ].getBool(); }
  inline bool getGridXY() const
    { return data()[m_idGridXY].getBool(); }
  inline bool getGridYZ() const
    { return data()[m_idGridYZ].getBool(); }
  inline bool getGridZX() const
    { return data()[m_idGridZX].getBool(); }
  inline bool getShowBox() const
    { return data()[m_idShowBox].getBool(); }
  // on unless switched off, so also for assistants saved before it existed
  bool getAxisColors() const {
    const TVariant &value = data()[m_idAxisColors];
    return value.isNone() || value.getBool();
  }
  // on unless switched off, like the axis colors
  bool getSnapStraight() const {
    const TVariant &value = data()[m_idSnapStraight];
    return value.isNone() || value.getBool();
  }

  // the guideline color for the given axis
  TPixelD getGuidelineColor(int axis, const TPixelD &color) const {
    return getAxisColors() ? axisColor(axis, color) : color;
  }

  // axis is 0, 1, 2 for X, Y, Z
  TVanishingPoint getVanishingPoint(int axis) const {
    return TVanishingPoint(axis == 0 ? m_vx : axis == 1 ? m_vy : m_vz);
  }

  // corners of a face going around it: its two given corners are opposite,
  // the vanishing points of its plane give the other two
  static bool getFaceCorners(const TPerspectiveFace &face,
                             const TVanishingPoint &va,
                             const TVanishingPoint &vb, TPointD corners[4]) {
    const TPointD &a = face.a;
    const TPointD &b = face.b;
    corners[0]       = a;
    corners[2]       = b;
    return lineCross(corners[1], a, b, va.directionFrom(a),
                     vb.directionFrom(b)) &&
           lineCross(corners[3], a, b, vb.directionFrom(a),
                     va.directionFrom(b)) &&
           TPerspectiveQuad(corners[0], corners[1], corners[2], corners[3])
               .isValid();
  }

  void onDataChanged(const TVariant &value) override {
    TAssistant::onDataChanged(value);
    m_xy.visible = !getParallelX() || !getParallelY();
    m_yz.visible = !getParallelY() || !getParallelZ();
    m_zx.visible = !getParallelZ() || !getParallelX();
    fixPoints();
  }


private:
  // axisB is -1 for a single axis
  void setIndicatorColors(const TStringId &id, int axisA, int axisB) {
    QStringList colors;
    for (int axis : {axisA, axisB})
      if (axis >= 0) {
        TPixelD color = axisColor(axis, TPixelD());
        colors << QColor::fromRgbF(color.r, color.g, color.b).name();
      }
    if (TBoolProperty *property =
            dynamic_cast<TBoolProperty *>(getProperties().getProperty(id)))
      property->setIndicatorColors(colors);
  }

  // a parallel axis dragged close to horizontal or vertical locks there
  void snapStraight(TAssistantPoint &axisPoint) const {
    TPointD d     = axisPoint.position - m_o.position;
    double length = norm(d);
    if (!(length > TConsts::epsilon)) return;
    double angle   = atan2(d.y, d.x);
    double quarter = round(angle / (M_PI / 2));
    if (fabs(angle - quarter * (M_PI / 2)) > straightSnapAngle) return;
    static const TPointD directions[4] = {TPointD(1, 0), TPointD(0, 1),
                                          TPointD(-1, 0), TPointD(0, -1)};
    axisPoint.position =
        m_o.position + directions[((int)quarter + 4) % 4] * length;
  }

  void fixAxisPoint(
    TPointD &a,
    const TAssistantPoint &v,
    const TPointD &oldV ) const
  {
    const TPointD &o = m_o.position;
    if (!v.visible)
      { a = o + v.position; return; }
    
    TPointD dv = v.position - o;
    TPointD oldDv = oldV - o;
    double l = norm2(oldDv);
    double ln = norm2(dv);
    if (!(l > TConsts::epsilon) || !(ln > TConsts::epsilon))
      return;
    
    double d = (a - o)*oldDv;
    a = o + dv*(d/l);
  }
  

  inline void fixAxisPoint(
    TAssistantPoint &a,
    const TAssistantPoint &v,
    const TPointD &oldV ) const
      { fixAxisPoint(a.position, v, oldV); }

  
  void fixVanishingPoint(
    TAssistantPoint &v,
    const TPointD &a,
    const TPointD &oldA ) const
  {
    const TPointD &o = m_o.position;
    TPointD da = a - o;
    if (!v.visible)
      { v.position = da; return; }
    
    TPointD oldDa = oldA - o;
    double l = norm2(oldDa);
    double ln = norm2(da);
    if (!(l > TConsts::epsilon) || !(ln > TConsts::epsilon))
      return;
    
    double d = (v.position - o)*oldDa;
    v.position = o + da*(d/l);
  }
  

  inline void fixVanishingPoint(
    TAssistantPoint &v,
    const TAssistantPoint &a,
    const TPointD &oldA ) const
      { fixVanishingPoint(v, a.position, oldA); }


  void fixVanishingPoint(
    TAssistantPoint &v,
    const TPointD &a0,
    const TPointD &a1,
    const TPointD &b0,
    const TPointD &b1 ) const
  {
    TPointD da = a1 - a0;
    TPointD db = b1 - b0;
    const TPointD ab = b0 - a0;
    double k = db.x*da.y - db.y*da.x;

    if ( (&v == &m_vx && getParallelX())
      || (&v == &m_vy && getParallelY())
      || (&v == &m_vz && getParallelZ()) )
        k = 0;
    
    if (fabs(k) > TConsts::epsilon) {
      double lb = (da.x*ab.y - da.y*ab.x)/k;
      v.position.x = lb*db.x + b0.x;
      v.position.y = lb*db.y + b0.y;
      v.visible = true;
    } else {
      v.position = da;
      v.visible = false;
    }
  }


  inline void fixVanishingPoint(
    TAssistantPoint &v,
    const TAssistantPoint &a0,
    const TAssistantPoint &a1,
    const TAssistantPoint &b0,
    const TAssistantPoint &b1 ) const
      { fixVanishingPoint(v, a0.position, a1.position, b0.position, b1.position); }

  
  static bool lineCross(
    TPointD &p,
    const TPointD &a,
    const TPointD &b,
    const TPointD &da,
    const TPointD &db )
  {
    double d = da.x*db.y - da.y*db.x;
    if (!(fabs(d) > TConsts::epsilon))
      return false;
    d = 1/d;
    p = TPointD(
      (a.y*db.x + b.x*db.y)*da.x - (a.x*da.y + b.y*da.x)*db.x,
      (a.y*da.x + b.x*da.y)*db.y - (a.x*db.y + b.y*db.x)*da.y )*d;
    return true;
  }
  

  void fixSidePoint(
    TPointD &p,
    const TPointD &a, // pass 'a' and 'b' by copy
    const TPointD &b, 
    const TAssistantPoint &va,
    const TAssistantPoint &vb ) const
  {
    
    TPointD da = va.visible ? va.position - a : va.position;
    TPointD db = vb.visible ? vb.position - b : vb.position;
    lineCross(p, a, b, da, db);
  }


  inline void fixSidePoint(
    TAssistantPoint &p,
    const TAssistantPoint &a,
    const TAssistantPoint &b,
    const TAssistantPoint &va,
    const TAssistantPoint &vb ) const
  { fixSidePoint(p.position, a.position, b.position, va, vb); }


  void fixSidePoints() {
    fixSidePoint(m_xy, m_x, m_y, m_vy, m_vx);
    fixSidePoint(m_yz, m_y, m_z, m_vz, m_vy);
    fixSidePoint(m_zx, m_z, m_x, m_vx, m_vz);
  }

  // when the stroke starts next to a division line of the face, guide it along
  // that very line instead of along a parallel one through the stroke start
  void addDivisionGuidelines(const TPointD &position, const TAffine &toTool,
                             const TPixelD &color, const TPerspectiveFace &face,
                             bool snap[3],
                             TGuidelineList &outGuidelines) const {
    TPointD c[4];
    if (!getFaceCorners(face, getVanishingPoint(face.axisA),
                        getVanishingPoint(face.axisB), c))
      return;
    TPerspectiveQuad quad(toTool * c[0], toTool * c[1], toTool * c[2],
                          toTool * c[3]);
    double u, v;
    if (!quad.isValid() || !quad.unproject(position, u, v)) return;

    // measure in cells
    int na = face.divisionsA;
    int nb = face.divisionsB;
    u *= na;
    v *= nb;
    if (u < -divisionSnapRange || u > na + divisionSnapRange ||
        v < -divisionSnapRange || v > nb + divisionSnapRange)
      return;

    // lines of constant u run along axis B, lines of constant v along axis A
    double i = round(u);
    double j = round(v);
    if (fabs(u - i) < divisionSnapRange) {
      outGuidelines.push_back(new TGuidelineDivision(
          getEnabled(), face.magnetism, getGuidelineColor(face.axisB, color),
          quad.point(i / na, 0), quad.point(i / na, 1), position));
      snap[face.axisB] = true;
    }
    if (fabs(v - j) < divisionSnapRange) {
      outGuidelines.push_back(new TGuidelineDivision(
          getEnabled(), face.magnetism, getGuidelineColor(face.axisA, color),
          quad.point(0, j / nb), quad.point(1, j / nb), position));
      snap[face.axisA] = true;
    }
  }

  void addGuideline(
    const TPointD &position,
    const TAffine &toTool,
    const TPixelD &color,
    const TAssistantPoint &v,
    TGuidelineList &outGuidelines ) const
  {
    if (v.visible) {
      TPointD p = toTool * v.position;
      if (tdistance2(p, position) > 4*TConsts::epsilon*TConsts::epsilon)
        outGuidelines.push_back(
          new TGuidelineRay(
            getEnabled(),
            getMagnetism(),
            color, 
            p,
            position ));
    } else {
      TPointD d = toTool.transformDirection(v.position);
      if (norm2(d) > 4*TConsts::epsilon*TConsts::epsilon)
        outGuidelines.push_back(
          new TGuidelineInfiniteLine(
            getEnabled(),
            getMagnetism(),
            color, 
            position,
            position + d ));
    }
  }
      
public:
  void onFixPoints() override {
    fixVanishingPoint(m_vx, m_o, m_x, m_y, m_xy);
    fixVanishingPoint(m_vy, m_o, m_y, m_x, m_xy);
    fixVanishingPoint(m_vz, m_o, m_z, m_x, m_zx);
    fixSidePoints();
  }

  void onMovePoint(TAssistantPoint &point, const TPointD &position) override {
    if (!point.visible)
      return;

    TPointD old = point.position;
    point.position = position;
    
    if (&point == &m_o) {
      TPointD d = m_o.position - old;
      m_x.position  += d;
      m_y.position  += d;
      m_z.position  += d;
      m_xy.position += d;
      m_yz.position += d;
      m_zx.position += d;
      if (m_vx.visible) m_vx.position += d;
      if (m_vy.visible) m_vy.position += d;
      if (m_vz.visible) m_vz.position += d;
    } else
    if (&point == &m_x) {
      if (getParallelX() && getSnapStraight()) snapStraight(m_x);
      fixVanishingPoint(m_vx, m_x, old);
      fixSidePoints();
    } else
    if (&point == &m_y) {
      if (getParallelY() && getSnapStraight()) snapStraight(m_y);
      fixVanishingPoint(m_vy, m_y, old);
      fixSidePoints();
    } else
    if (&point == &m_z) {
      if (getParallelZ() && getSnapStraight()) snapStraight(m_z);
      fixVanishingPoint(m_vz, m_z, old);
      fixSidePoints();
    } else
    if (&point == &m_xy) {
      fixVanishingPoint(m_vx, m_o, m_x, m_y, m_xy);
      fixVanishingPoint(m_vy, m_o, m_y, m_x, m_xy);
      fixSidePoints();
    } else
    if (&point == &m_yz) {
      fixVanishingPoint(m_vy, m_o, m_y, m_z, m_yz);
      fixVanishingPoint(m_vz, m_o, m_z, m_y, m_yz);
      fixSidePoints();
    } else
    if (&point == &m_zx) {
      fixVanishingPoint(m_vz, m_o, m_z, m_x, m_zx);
      fixVanishingPoint(m_vx, m_o, m_x, m_z, m_zx);
      fixSidePoints();
    } else
    if (&point == &m_vx) {
      fixAxisPoint(m_x, m_vx, old);
      fixSidePoints();
    } else
    if (&point == &m_vy) {
      fixAxisPoint(m_y, m_vy, old);
      fixSidePoints();
    } else
    if (&point == &m_vz) {
      fixAxisPoint(m_z, m_vz, old);
      fixSidePoints();
    }
  }

  void getGuidelines(
    const TPointD &position,
    const TAffine &toTool,
    const TPixelD &color,
    TGuidelineList &outGuidelines ) const override
  {
    // a division line of a divider's face replaces the guideline to the
    // vanishing point it heads for
    bool snap[3] = {};
    TGuidelineList divisions;
    for (size_t i = 0; i < m_faces.size(); ++i)
      addDivisionGuidelines(position, toTool, color, m_faces[i], snap,
                            divisions);

    if (!snap[0])
      addGuideline(position, toTool, getGuidelineColor(0, color), m_vx,
                   outGuidelines);
    if (!snap[1])
      addGuideline(position, toTool, getGuidelineColor(1, color), m_vy,
                   outGuidelines);
    if (!snap[2])
      addGuideline(position, toTool, getGuidelineColor(2, color), m_vz,
                   outGuidelines);
    outGuidelines.insert(outGuidelines.end(), divisions.begin(),
                         divisions.end());
  }

  void drawGrid(
    const TAssistantPoint &vx,
    const TAssistantPoint &vy,
    const TPointD &y ) const
  {
    double alpha = getDrawingGridAlpha();
    const TPointD &o = m_o.position;
    
    if (!vx.visible && !vy.visible) {
      TAssistantLine::drawGrid(
        o, o + vx.position, o, y, false, false, false, alpha );
      return;
    }
    
    if (!vx.visible) {
      TAssistantLine::drawGrid(
        vy.position, vy.position + vx.position, o, y, false, false, true, alpha );
      return;
    }
    
    TPointD p = y;
    if (vy.visible) {
      const TPointD &a = vx.position;
      const TPointD &b = o;
      const TPointD da = y - a;
      const TPointD db = vy.position - vx.position;
      lineCross(p, a, b, da, db);
    }
    
    TAssistantVanishingPoint::drawPerspectiveGrid(vx.position, o, p, alpha);
  }
  
  void drawVanishingPoint(const TAssistantPoint &v, double pixelSize, double alpha) const {
    if (!v.visible)
      return;
    const TPointD &p = v.position;
    TPointD dx(20.0*pixelSize, 0.0);
    TPointD dy(0.0, 10.0*pixelSize);
    drawSegment(p-dx-dy, p+dx+dy, pixelSize, alpha);
    drawSegment(p-dx+dy, p+dx-dy, pixelSize, alpha);
  }

  void drawBox(double alpha) const {
    double pixelSize = sqrt(tglGetPixelSize2());
    TPointD xyz;
    fixSidePoint(xyz, m_xy.position, m_zx.position, m_vz, m_vy);
    // pairs of ends of the four edges along each axis
    const TPointD *edges[3][8] = {
        {&m_o.position, &m_x.position, &m_y.position, &m_xy.position,
         &m_z.position, &m_zx.position, &m_yz.position, &xyz},
        {&m_o.position, &m_y.position, &m_x.position, &m_xy.position,
         &m_z.position, &m_yz.position, &m_zx.position, &xyz},
        {&m_o.position, &m_z.position, &m_x.position, &m_zx.position,
         &m_y.position, &m_yz.position, &m_xy.position, &xyz}};
    bool colored = getAxisColors();
    for (int axis = 0; axis < 3; ++axis) {
      TAxisColorScope color(colored, axis);
      for (int i = 0; i < 8; i += 2)
        drawSegment(*edges[axis][i], *edges[axis][i + 1], pixelSize, alpha);
    }
  }

  void draw(TToolViewer*, bool enabled) const override {
    double pixelSize = sqrt(tglGetPixelSize2());
    double alpha = getDrawingAlpha(enabled);
    // each grid of a plane is two sets of lines, one along each of its axes
    bool colored = getAxisColors();
    {
      TAxisColorScope color(colored, 0);
      drawVanishingPoint(m_vx, pixelSize, alpha);
      if (getGridXY()) drawGrid(m_vx, m_vy, m_y.position);
      if (getGridZX()) drawGrid(m_vx, m_vz, m_z.position);
    }
    {
      TAxisColorScope color(colored, 1);
      drawVanishingPoint(m_vy, pixelSize, alpha);
      if (getGridXY()) drawGrid(m_vy, m_vx, m_x.position);
      if (getGridYZ()) drawGrid(m_vy, m_vz, m_z.position);
    }
    {
      TAxisColorScope color(colored, 2);
      drawVanishingPoint(m_vz, pixelSize, alpha);
      if (getGridYZ()) drawGrid(m_vz, m_vy, m_y.position);
      if (getGridZX()) drawGrid(m_vz, m_vx, m_x.position);
    }
    if (getShowBox())
      drawBox(alpha);
  }

  void drawEdit(TToolViewer *viewer) const override {
    if (!getShowBox()) drawBox(getDrawingAlpha(false));
    TAssistant::drawEdit(viewer);
  }
};

//*****************************************************************************************
//    TAssistantPerspectiveDivider implementation
//*****************************************************************************************

//! Splits a face of a perspective into equal parts and marks its center.
//! The perspective comes from a TAssistantPerspective of the same image.
class TAssistantPerspectiveDivider final : public TAssistant {
  Q_DECLARE_TR_FUNCTIONS(TAssistantPerspectiveDivider)
public:
  const TStringId m_idPlane;
  const TStringId m_idDivisionsA;
  const TStringId m_idDivisionsB;

protected:
  // opposite corners of the face
  TAssistantPoint &m_a;
  TAssistantPoint &m_b;

  // the vanishing points of the face's plane, as of the last onLink
  mutable bool m_linked;
  mutable TVanishingPoint m_va;
  mutable TVanishingPoint m_vb;
  mutable bool m_axisColors;

public:
  TAssistantPerspectiveDivider(TMetaObject &object)
      : TAssistant(object)
      , m_idPlane("plane")
      , m_idDivisionsA("divisionsA")
      , m_idDivisionsB("divisionsB")
      , m_a(addPoint("a", TAssistantPoint::CircleCross))
      , m_b(addPoint("b", TAssistantPoint::CircleFill, TPointD(80, 50)))
      , m_linked()
      , m_axisColors() {
    TEnumProperty *plane = new TEnumProperty(m_idPlane.str());
    plane->addValue(L"XY");
    plane->addValue(L"YZ");
    plane->addValue(L"ZX");
    plane->setIndex(getPlane());
    addProperty(plane);
    addProperty(
        createSpinProperty(m_idDivisionsA, getDivisionsA(), 1, maxDivisions));
    addProperty(
        createSpinProperty(m_idDivisionsB, getDivisionsB(), 1, maxDivisions));
  }

  static QString getLocalName() { return tr("Perspective Divider"); }

  void updateTranslation() const override {
    TAssistant::updateTranslation();
    setTranslation(m_idPlane, tr("Plane"));
    setTranslation(m_idDivisionsA, tr("Divisions A"));
    setTranslation(m_idDivisionsB, tr("Divisions B"));
  }

  // 0, 1, 2 for XY, YZ, ZX
  int getPlane() const {
    const std::string &plane = data()[m_idPlane].getString();
    return plane == "YZ" ? 1 : plane == "ZX" ? 2 : 0;
  }
  int getDivisionsA() const { return getDivisions(m_idDivisionsA); }
  int getDivisionsB() const { return getDivisions(m_idDivisionsB); }

  TPerspectiveFace getFace() const {
    TPerspectiveFace face;
    face.a          = m_a.position;
    face.b          = m_b.position;
    face.axisA      = getPlane();
    face.axisB      = (face.axisA + 1) % 3;
    face.divisionsA = getDivisionsA();
    face.divisionsB = getDivisionsB();
    face.magnetism  = getMagnetism();
    return face;
  }

  // a divider follows the closest perspective created before it, or failing
  // that the first one created after it
  static const TAssistantPerspective *findPerspective(
      const TMetaObjectListCW &objects, const TAssistantBase *divider) {
    const TAssistantPerspective *perspective = nullptr;
    bool passedDivider                       = false;
    for (TMetaObjectListCW::iterator i = objects.begin(); i != objects.end();
         ++i) {
      if (!*i) continue;
      if ((*i)->handler() == divider)
        passedDivider = true;
      else if (const TAssistantPerspective *p =
                   (*i)->getHandler<TAssistantPerspective>())
        perspective = p;
      if (passedDivider && perspective) break;
    }
    return perspective;
  }

protected:
  int getDivisions(const TStringId &id) const {
    int count = (int)data()[id].getDouble();
    return std::max(1, std::min(count, maxDivisions));
  }

  void onSetDefaults() override {
    data()[m_idPlane].setString("XY");
    data()[m_idDivisionsA].setDouble(2);
    data()[m_idDivisionsB].setDouble(2);
    TAssistant::onSetDefaults();
  }

  void updateProperty(const TStringId &name, const TVariant &value) override {
    if (name != m_idDivisionsA && name != m_idDivisionsB) {
      TAssistant::updateProperty(name, value);
      return;
    }
    // the property throws on a count out of its range, which a hand edited
    // file can hold and a field being created passes through
    TProperty *property = getProperties().getProperty(name);
    if (TIntProperty *intProperty = dynamic_cast<TIntProperty *>(property))
      intProperty->setValue(getDivisions(name));
  }

  void onLink(const TMetaObjectListCW &objects) const override {
    const TAssistantPerspective *perspective = findPerspective(objects, this);
    m_linked                                 = perspective != nullptr;
    if (!perspective) return;
    int plane    = getPlane();
    m_va         = perspective->getVanishingPoint(plane);
    m_vb         = perspective->getVanishingPoint((plane + 1) % 3);
    m_axisColors = perspective->getAxisColors();
  }

public:
  void draw(TToolViewer *, bool enabled) const override {
    double pixelSize      = sqrt(tglGetPixelSize2());
    double alpha          = getDrawingAlpha(enabled);
    TPerspectiveFace face = getFace();

    TPointD c[4];
    if (!m_linked ||
        !TAssistantPerspective::getFaceCorners(face, m_va, m_vb, c)) {
      // there is no perspective to follow, or these corners do not make a
      // face in it
      unsigned int oldFlags = drawFlags;
      drawFlags |= DRAW_ERROR;
      drawSegment(face.a, face.b, pixelSize, alpha);
      drawFlags = oldFlags;
      return;
    }
    TPerspectiveQuad quad(c[0], c[1], c[2], c[3]);

    // edges 0-1 and 2-3 run along axis A, the other two along axis B
    for (int i = 0; i < 4; ++i) {
      TAxisColorScope color(m_axisColors, i % 2 ? face.axisB : face.axisA);
      drawSegment(c[i], c[(i + 1) % 4], pixelSize, alpha);
    }
    // lines of constant u run along axis B, lines of constant v along axis A
    {
      TAxisColorScope color(m_axisColors, face.axisB);
      for (int i = 1; i < face.divisionsA; ++i) {
        double u = (double)i / face.divisionsA;
        drawSegment(quad.point(u, 0), quad.point(u, 1), pixelSize, alpha);
      }
    }
    {
      TAxisColorScope color(m_axisColors, face.axisA);
      for (int i = 1; i < face.divisionsB; ++i) {
        double v = (double)i / face.divisionsB;
        drawSegment(quad.point(0, v), quad.point(1, v), pixelSize, alpha);
      }
    }

    // the diagonals cross at the center of the face
    double gridAlpha = getDrawingGridAlpha();
    drawSegment(c[0], c[2], pixelSize, gridAlpha);
    drawSegment(c[1], c[3], pixelSize, gridAlpha);
    drawDot(quad.point(0.5, 0.5), alpha);
  }
};

void TAssistantPerspective::onLink(const TMetaObjectListCW &objects) const {
  m_faces.clear();
  for (TMetaObjectListCW::iterator i = objects.begin(); i != objects.end(); ++i)
    if (*i)
      if (const TAssistantPerspectiveDivider *divider =
              (*i)->getHandler<TAssistantPerspectiveDivider>())
        if (divider->getEnabled() &&
            TAssistantPerspectiveDivider::findPerspective(objects, divider) ==
                this)
          m_faces.push_back(divider->getFace());
}

//*****************************************************************************************
//    Registration
//*****************************************************************************************

static TAssistantTypeT<TAssistantPerspective> assistantPerspective("assistantPerspective");
static TAssistantTypeT<TAssistantPerspectiveDivider>
    assistantPerspectiveDivider("assistantPerspectiveDivider");
