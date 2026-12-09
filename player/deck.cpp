// ATP is data only. The Player does not evaluate ATHENA source or open a vault.
#include "deck.hpp"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QtEndian>
#include <QXmlStreamReader>
#include <stdexcept>
#include <zlib.h>

namespace {
void require (bool ok,const char* error) { if (!ok) throw std::runtime_error (error); }
QRectF bounds (const QJsonValue& v) {
  const auto a=v.toArray ();
  require (a.size ()==4,"Invalid layer bounds");
  return {a[0].toDouble (),a[1].toDouble (),a[2].toDouble (),a[3].toDouble ()};
}
std::unique_ptr<QSvgRenderer> artwork (const QByteArray& bytes) {
  QXmlStreamReader xml (bytes);
  while (!xml.atEnd ()) {
    xml.readNext ();
    if (xml.isStartElement ()) for (const auto& a: xml.attributes ())
      if (a.name()==u"href") require (a.value ().startsWith (u"#") || a.value ().startsWith (u"data:image/"),
                                      "External resource in ATP slide");
  }
  require (!xml.hasError (),"Malformed slide artwork");
  auto svg=std::make_unique<QSvgRenderer> ();
  require (svg->load (bytes),"Unsupported slide artwork");
  require (!svg->animated (),"Animation must use the ATP timeline");
  return svg;
}
}
PlayerDeck PlayerDeck::open (const QString& name) {
  QFile f (name);
  if (!f.open (QIODevice::ReadOnly)) throw std::runtime_error (f.errorString ().toStdString ());
  constexpr int limit=256*1024*1024;
  require (f.size ()>=8 && f.size ()<=limit && f.read (4)=="ATP1","Not a supported ATP slideshow");
  const auto bytes=f.readAll ();
  require (bytes.size ()>=4,"Truncated ATP header");
  const auto length=qFromBigEndian<quint32> (bytes.constData ());
  require (length>0 && length<=limit,"ATP manifest too large");
  QByteArray json (length,Qt::Uninitialized);
  uLongf used=length;
  require (uncompress (reinterpret_cast<Bytef*> (json.data ()),&used,
                       reinterpret_cast<const Bytef*> (bytes.constData ()+4),
                       bytes.size ()-4)==Z_OK && used==length,"Damaged ATP manifest");
  const auto root=QJsonDocument::fromJson (json).object ();
  require (root["version"].toInt ()==1,"Unsupported ATP version");
  PlayerDeck deck;
  for (const auto entry: root["pages"].toArray ()) {
    PlayerPage p;
    auto& scene=*p.scene;
    auto v=entry.toObject ();
    scene.size={v["width"].toInt (),v["height"].toInt ()};
    require (!scene.size.isEmpty (),"Invalid ATP page size");
    p.background=QColor (v["background"].toString ());
    auto tr=v["transition"].toObject ();
    auto str=[](const QJsonValue& s) {return s.toString ().toStdString ();};
    scene.motion.change={str(tr["type"]),str(tr["direction"]),tr["duration"].toInt ()};
    QSet<QString> ids;
    for (const auto frame: v["frames"].toArray ()) {
      auto a=frame.toObject (); auto id=a["id"].toString ();
      require (!id.isEmpty () && !ids.contains (id),"Invalid animation frame identity");
      ids.insert (id);
      scene.motion.frames.push_back ({str(a["id"]),str(a["name"]),str(a["trigger"])});
    }
    for (const auto object: v["objects"].toArray ()) {
      athena::slides::motion::object o;
      for (const auto effect: object.toArray ()) {
        auto a=effect.toObject ();
        require (ids.contains (a["frame"].toString ()),"Animation refers to missing frame");
        int duration=a["duration"].toInt ();
        require (duration>=1 && duration<=athena::slides::motion::max_duration_ms,"Invalid effect duration");
        o.effects.push_back ({str(a["frame"]),str(a["category"]),str(a["type"]),str(a["direction"]),duration});
      }
      scene.motion.objects.push_back (std::move (o));
    }
    scene.object_bounds.resize (scene.motion.objects.size ());
    for (const auto layer: v["layers"].toArray ()) {
      auto a=layer.toObject (); auto r=bounds (a["bounds"]); QTMSlideLayer l;
      for (const auto owner: a["owners"].toArray ()) {
        int n=owner.toInt (-1);
        require (n>=0 && n<int(scene.object_bounds.size ()),"Layer refers to missing object");
        l.owners.push_back (n); scene.object_bounds[n]=scene.object_bounds[n].united (r);
      }
      scene.layers.push_back (std::move (l));
      p.artwork.push_back (artwork (a["svg"].toString ().toUtf8 ()));
    }
    for (const auto link: v["links"].toArray ()) {
      auto a=link.toObject (); scene.links.emplace_back (bounds (a["bounds"]),a["target"].toString ());
    }
    p.timeline=std::make_unique<QTMSlideTimeline> (p.scene);
    deck.pages.push_back (std::move (p));
  }
  require (!deck.pages.empty (),"Empty ATP slideshow");
  for (const auto row: root["outline"].toArray ()) {
    auto a=row.toObject (); int n=a["page"].toInt (-1);
    require (n>=0 && n<int(deck.pages.size ()),"Invalid outline destination");
    deck.targets.insert (a["target"].toString (),n);
    if (a["section"].toBool ()) deck.sections.append ({a["label"].toString (),n});
  }
  return deck;
}
