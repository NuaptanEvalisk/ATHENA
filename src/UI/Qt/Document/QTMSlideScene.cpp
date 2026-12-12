// Retain paint order and transparent animated objects without screenshot crops.
// GPL-3.0-or-later.
#include "UI/Qt/Document/QTMSlideScene.hpp"
#include "UI/Qt/Document/QTMSlideTimeline.hpp"
#include "UI/Qt/Rendering/qt_renderer.hpp"
#include "UI/Qt/Rendering/qt_picture.hpp"
#include "UI/Qt/Toolkit/qt_utilities.hpp"
#include "Editor/Engine/edit_typeset.hpp"
#include "Editor/Commands/edit_interface.hpp"
#include "Document/Model/slide_outline.hpp"
#include "Rendering/Fonts/Freetype/tt_face.hpp"
#include "Rendering/Fonts/shaped_text.hpp"
#include FT_OUTLINE_H
#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSvgGenerator>
#include <QSvgRenderer>
#include <QPaintEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPicture>
#include <QRunnable>
#include <QThreadPool>
#include <algorithm>
#include <cmath>

namespace {
class slide_renderer: public qt_renderer_rep {
  QTMSlideScene& scene;
public:
  slide_renderer (QPainter& painter, QSize size, QTMSlideScene& output):
    qt_renderer_rep (&painter, 1.0, size.width (), size.height (), true), scene (output) {}
  void href (string ref, SI x1, SI y1, SI x2, SI y2) override {
    if (!starts (ref, "#athena-slide-")) return;
    double a,b,c,d;
    decode (x1, y1, a, b); decode (x2, y2, c, d);
    scene.links.emplace_back (QRectF (QPointF (a,d), QPointF (c,b)),
                              QString::fromUtf8 (ref.data ()+1, N(ref)-1));
  }
};

// Resolve the same physical glyphs as the shaper, including collection faces,
// variable instances and MATH variants. Only outlines actually painted travel.
class vector_slide_renderer final: public slide_renderer {
public:
  using slide_renderer::slide_renderer;
  void draw (int c, font_glyphs font, SI x, SI y) override {
    athena::text::physical_font_source src;
    if (!font->physical_source (src)) return slide_renderer::draw (c, font, x, y);
    const tt_face face= load_tt_face (src.file);
    const glyph g= font->get (c);
    if (is_nil (g)) return;
    auto ft= face->ft_face;
    if (!ft || !ft->units_per_EM || FT_Load_Glyph (ft, g->index, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP) ||
        ft->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
      return slide_renderer::draw (c, font, x, y);
    QPainterPath outline;
    outline.setFillRule (Qt::WindingFill);
    static const FT_Outline_Funcs ops {
      [] (const FT_Vector* p, void* u) { static_cast<QPainterPath*> (u)->moveTo (p->x,p->y); return 0; },
      [] (const FT_Vector* p, void* u) { static_cast<QPainterPath*> (u)->lineTo (p->x,p->y); return 0; },
      [] (const FT_Vector* a, const FT_Vector* b, void* u) {
        static_cast<QPainterPath*> (u)->quadTo (a->x,a->y,b->x,b->y); return 0; },
      [] (const FT_Vector* a, const FT_Vector* b, const FT_Vector* c, void* u) {
        static_cast<QPainterPath*> (u)->cubicTo (a->x,a->y,b->x,b->y,c->x,c->y); return 0; },
      0, 0
    };
    if (FT_Outline_Decompose (&ft->glyph->outline, &ops, &outline))
      throw std::runtime_error ("Cannot export glyph outline");
    double px, py;
    decode (x,y,px,py);
    const double unit= double (src.point_size)*PIXEL/(72.0*ft->units_per_EM*pixel);
    painter->save ();
    painter->translate (px, py);
    painter->scale (unit*src.horizontal_dpi, -unit*src.vertical_dpi);
    painter->fillPath (outline, painter->pen ().brush ());
    painter->restore ();
  }
  void draw_utf8 (const athena::text::shaped_text& run, std::string_view text, SI x, SI y) override {
    if (!run.bitmaps.empty ()) return slide_renderer::draw_utf8 (run, text, x, y);
    for (const auto& g: run.glyphs) draw (0x0c000000 + g.index, run.glyph_source, x+g.x, y+g.y);
  }
  void draw_scalable (scalable im, SI x, SI y, int alpha) override {
    if (im->get_type () != scalable_image || im->get_effect () != tree (""))
      return slide_renderer::draw_scalable (im,x,y,alpha);
    const QString file= to_qstring (concretize (im->get_name ()));
    rectangle r= im->get_logical_extents ();
    double x1,y1,x2,y2;
    decode (x-r->x1,y-r->y1,x1,y1);
    decode (x-r->x1+(r->x2-r->x1),y-r->y1+(r->y2-r->y1),x2,y2);
    const QRectF bounds (QPointF (x1,y2), QPointF (x2,y1));
    painter->save ();
    painter->setOpacity (painter->opacity ()*alpha/255.);
    bool painted= false;
    if (file.endsWith (".svg", Qt::CaseInsensitive)) {
      QSvgRenderer svg (file);
      if (svg.isValid ()) { svg.render (painter,bounds); painted= true; }
    } else {
      QImage original (file);
      if (!original.isNull ()) { painter->drawImage (bounds,original); painted= true; }
    }
    painter->restore ();
    if (!painted) slide_renderer::draw_scalable (im,x,y,alpha);
  }
};
struct record {
  QPicture picture;
  std::vector<int> owners;
};

// QPainter retains all save/restore and clipping state on the source device.
// Each consecutive ownership run gets a fresh recording, in original z order.
class layer_engine final: public QPaintEngine {
  QPainter output;
  std::vector<int> owners;
  std::vector<record> records;
  const athena::slides::motion::page& motion;
public:
  explicit layer_engine (const athena::slides::motion::page& p): QPaintEngine (AllFeatures), motion (p) {}
  bool begin (QPaintDevice*) override { return true; }
  bool end () override { if (output.isActive ()) output.end (); return true; }
  Type type () const override { return User; }
  void updateState (const QPaintEngineState&) override {}
  void source (const path& inverse) {
    std::vector<int> source;
    for (path p= inverse; !is_nil (p); p= p->next) source.push_back (p->item);
    std::reverse (source.begin (), source.end ());
    owners.clear ();
    for (size_t i=0; i<motion.objects.size (); ++i) {
      const auto& prefix= motion.objects[i].source_path;
      if (prefix.size () <= source.size () && std::equal (prefix.begin (), prefix.end (), source.begin ()))
        owners.push_back (int (i));
    }
  }
  std::vector<record> take () { end (); return std::move (records); }
  QPainter& paint () {
    if (records.empty () || records.back ().owners != owners) {
      if (output.isActive ()) output.end ();
      records.push_back ({QPicture (), owners});
      output.begin (&records.back ().picture);
    }
    const auto* p= painter ();
    output.setWorldTransform (p->combinedTransform ());
    output.setPen (p->pen ()); output.setBrush (p->brush ());
    output.setFont (p->font ()); output.setOpacity (p->opacity ());
    output.setBrushOrigin (p->brushOrigin ());
    output.setBackground (p->background ()); output.setBackgroundMode (p->backgroundMode ());
    output.setCompositionMode (p->compositionMode ());
    output.setRenderHints (output.renderHints (), false);
    output.setRenderHints (p->renderHints ());
    output.setClipping (false);
    if (p->hasClipping ()) output.setClipPath (p->clipPath ());
    return output;
  }
  void drawRects (const QRectF* r, int n) override { paint ().drawRects (r, n); }
  void drawLines (const QLineF* r, int n) override { paint ().drawLines (r, n); }
  void drawEllipse (const QRectF& r) override { paint ().drawEllipse (r); }
  void drawPath (const QPainterPath& p) override { paint ().drawPath (p); }
  void drawPolygon (const QPointF* p, int n, PolygonDrawMode mode) override {
    if (mode == PolylineMode) paint ().drawPolyline (p, n);
    else if (mode == ConvexMode) paint ().drawConvexPolygon (p, n);
    else paint ().drawPolygon (p, n, mode == WindingMode ? Qt::WindingFill : Qt::OddEvenFill);
  }
  void drawImage (const QRectF& r, const QImage& image, const QRectF& source, Qt::ImageConversionFlags flags) override {
    paint ().drawImage (r, image, source, flags);
  }
  void drawPixmap (const QRectF& r, const QPixmap& image, const QRectF& source) override {
    paint ().drawImage (r, image.toImage (), source);
  }
  void drawTextItem (const QPointF& p, const QTextItem& text) override { paint ().drawTextItem (p, text); }
};
class layer_device final: public QPaintDevice {
  QSize size;
public:
  layer_engine engine;
  layer_device (QSize s, const athena::slides::motion::page& p): size (s), engine (p) {}
  QPaintEngine* paintEngine () const override { return const_cast<layer_engine*> (&engine); }
protected:
  int metric (PaintDeviceMetric m) const override {
    switch (m) {
    case PdmWidth: return size.width ();
    case PdmHeight: return size.height ();
    case PdmWidthMM: return qRound (size.width ()*25.4/96.0);
    case PdmHeightMM: return qRound (size.height ()*25.4/96.0);
    case PdmDepth: return 32;
    case PdmDpiX: case PdmDpiY: case PdmPhysicalDpiX: case PdmPhysicalDpiY: return 96;
    case PdmDevicePixelRatio: return 1;
    case PdmDevicePixelRatioScaled: return devicePixelRatioFScale ();
    default: return 0;
    }
  }
};

QColor slide_brush_qcolor (brush b) {
  int r,g,blue,a;
  get_rgb_color (b->get_color (),r,g,blue,a);
  return QColor (r,g,blue,a);
}

QImage division_backdrop (QSize size, QColor background, tree color,
                          const athena::slides::motion::page& motion, const std::vector<record>& records) {
  auto base= std::make_shared<QTMSlideScene> ();
  base->motion= motion;
  for (const auto& rec: records) base->layers.push_back ({{},{},rec.owners});
  const auto initial= QTMSlideTimeline (base).state (0);
  const QSize sample= size.scaled (512,512,Qt::KeepAspectRatio).expandedTo ({1,1});
  QImage image (sample,QImage::Format_ARGB32_Premultiplied);
  image.fill (background);
  QPainter back (&image);
  back.scale (double (sample.width ())/size.width (),double (sample.height ())/size.height ());
  for (size_t i=0; i<records.size (); ++i)
    if (initial[i].opacity > 0) back.drawPicture (0,0,records[i].picture);
  back.end ();
  const QSize coarse= sample.scaled (56,56,Qt::KeepAspectRatio).expandedTo ({1,1});
  image= image.scaled (coarse,Qt::IgnoreAspectRatio,Qt::SmoothTransformation)
              .scaled (sample,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
  QColor tint= slide_brush_qcolor (brush (color));
  tint.setAlphaF (0.60);
  QPainter glass (&image);
  glass.fillRect (image.rect (),tint);
  glass.end ();
  return image;
}

double cover_title_scale (box title, double w, double h, double scale) {
  return std::min ({scale, 0.84*w/std::max<SI> (1,title->w ()),
                           0.70*h/std::max<SI> (1,title->h ())});
}

record division_cover (edit_typeset_rep& typeset, const edit_typeset_rep::playback_step& step,
                       const QSize size, double scale, QColor background,
                       const athena::slides::motion::page& motion, const std::vector<record>& records) {
  const QImage image= division_backdrop (size,background,step.tint,motion,records);
  box title= step.title;
  const double fit= cover_title_scale (title,size.width (),size.height (),scale);
  const QSize title_size (std::max (1,int (std::ceil (fit*title->w ()))),
                          std::max (1,int (std::ceil (fit*title->h ()))));
  QTMSlideScene foreground;
  layer_device device (title_size,foreground.motion);
  QPainter text;
  vector_slide_renderer renderer (text,title_size,foreground);
  renderer.begin (&device);
  renderer.set_zoom_factor (fit*std_shrinkf*PIXEL,false);
  typeset.paint_thumbnail_page (&renderer,{title});
  renderer.end ();
  record result;
  QPainter out (&result.picture);
  const QRect bounds (QPoint (),size);
  out.setRenderHint (QPainter::SmoothPixmapTransform);
  out.drawImage (bounds,image);
  const QPoint origin ((size.width ()-title_size.width ())/2,(size.height ()-title_size.height ())/2);
  for (const auto& rec: device.engine.take ()) out.drawPicture (origin,rec.picture);
  out.end ();
  return result;
}
}

void qtm_print_slide_cover (edit_typeset_rep& typeset, renderer_rep* pdf, box page, box title,
                            tree tint, tree background, const athena::slides::motion::page& motion) {
  const SI w= page->w (), h= page->h ();
  const QSize size= QSize (w,h).scaled (1024,1024,Qt::KeepAspectRatio);
  layer_device device (size,motion);
  QPainter painter;
  QTMSlideScene scene;
  slide_renderer renderer (painter,size,scene);
  renderer.begin (&device);
  renderer.set_zoom_factor (double (size.width ())/w*std_shrinkf*PIXEL,false);
  renderer.set_background (background);
  renderer.source_paint= [&] (const path& ip) { device.engine.source (ip); };
  typeset.paint_thumbnail_page (&renderer,{page});
  renderer.end ();
  const auto image= division_backdrop (size,slide_brush_qcolor (brush (background)),
                                       tint,motion,device.engine.take ());
  pdf->draw_picture_scaled (qt_picture (image,0,0),0,-h,w,h);
  const double fit= cover_title_scale (title,w,h,1.0);
  pdf->set_transformation (scaling (fit,point ((w-fit*(title->x1+title->x2))/2,
                                              (-h-fit*(title->y1+title->y2))/2)));
  rectangles drawn;
  title->redraw (pdf,path (),drawn);
  pdf->reset_transformation ();
}

void qtm_record_slide_scene (edit_typeset_rep& typeset, int index, QSize available,
  std::function<void (std::shared_ptr<const QTMSlideScene>)> complete) {
  const auto step= typeset.slideshow_step (index);
  const auto target= typeset.slideshow_page_box (step.slide);
  const box page= target.page;
  if (is_nil (page)) throw std::runtime_error ("Slideshow page has no layout");
  const double w= page->x2-page->x1, h= page->y2-page->y1;
  const double scale= std::min (available.width ()/w, available.height ()/h);
  const QSize size (std::max (1, int (std::ceil (w*scale))), std::max (1, int (std::ceil (h*scale))));
  auto scene= std::make_shared<QTMSlideScene> ();
  scene->size= size;
  const tree background= effective_document_background (typeset.get_init_value ("bg-color"));
  brush background_brush (background);
  int red, green, blue, alpha;
  get_rgb_color (background_brush->get_color (), red, green, blue, alpha);
  const QColor background_color (red, green, blue, alpha);
  const auto& pages= typeset.slideshow_motion_pages ();
  if (step.slide < int (pages.size ())) scene->motion= pages[step.slide];
  layer_device device (size, scene->motion);
  QPainter painter;
  slide_renderer renderer (painter, size, *scene);
  renderer.begin (&device);
  renderer.set_zoom_factor (scale*std_shrinkf*PIXEL, false);
  renderer.set_background (background);
  renderer.source_paint= [&] (const path& ip) { device.engine.source (ip); };
  typeset.paint_thumbnail_page (&renderer, target);
  renderer.end ();
  auto records= device.engine.take ();
  if (!is_nil (step.title)) {
    records= {division_cover (typeset,step,size,scale,background_color,scene->motion,records)};
    scene->motion= {};
    scene->links.clear ();
  }
  QThreadPool::globalInstance ()->start (QRunnable::create (
    [scene, records= std::move (records), size, background_color, complete= std::move (complete)] () mutable {
      scene->full= QImage (size, QImage::Format_ARGB32_Premultiplied);
      scene->full.fill (background_color);
      scene->layers.push_back ({scene->full, QRect (QPoint (), size), {}});
      scene->object_bounds.resize (scene->motion.objects.size ());
      QPainter full (&scene->full);
      for (auto& record: records) {
        QRect bounds= record.picture.boundingRect ().adjusted (-2, -2, 2, 2).intersected (QRect (QPoint (), size));
        if (bounds.isEmpty ()) continue;
        QImage pixels (bounds.size (), QImage::Format_ARGB32_Premultiplied);
        pixels.setDotsPerMeterX (qRound (record.picture.logicalDpiX ()/0.0254));
        pixels.setDotsPerMeterY (qRound (record.picture.logicalDpiY ()/0.0254));
        pixels.fill (Qt::transparent);
        QPainter p (&pixels);
        p.translate (-bounds.topLeft ());
        p.drawPicture (0, 0, record.picture);
        p.end ();
        full.drawImage (bounds.topLeft (), pixels);
        for (int owner: record.owners)
          scene->object_bounds[owner]= scene->object_bounds[owner].united (bounds);
        scene->layers.push_back ({std::move (pixels), bounds, std::move (record.owners)});
      }
      full.end ();
      qt_post_to_main_thread ([scene, complete= std::move (complete)] { complete (scene); });
    }));
}

void qtm_export_player_deck (edit_typeset_rep& typeset, const QString& destination) {
  const athena::slides::deck_structure deck (typeset.the_buffer ());
  if (!deck.count) throw std::runtime_error ("ATP export requires a slideshow document");
  typeset.prepare_slideshow_pages ();
  const auto& animations= typeset.slideshow_motion_pages ();
  QJsonArray pages, outline;
  const tree entries= deck.outline (true);
  for (int i=0; i<N(entries); ++i)
    outline.append (QJsonObject {{"label",to_qstring (entries[i][0]->label)},
      {"level",as_int (entries[i][1])},{"page",as_int (entries[i][2])},
      {"target",to_qstring (entries[i][4]->label)},{"section",entries[i][3]=="false"}});
  for (int i=0,n=deck.playback_count (); i<n; ++i) {
    const auto step= typeset.slideshow_step (i);
    const auto target= typeset.slideshow_page_box (step.slide);
    const box page= target.page;
    if (is_nil (page)) throw std::runtime_error ("Missing slide layout during ATP export");
    // The vector coordinate system depends on the page, never on a viewport.
    const int unit= PIXEL;
    const QSize size (int (std::ceil (double (page->x2-page->x1)/unit)),
                      int (std::ceil (double (page->y2-page->y1)/unit)));
    if (size.isEmpty ()) throw std::runtime_error ("Slide has no drawable area");
    QTMSlideScene scene;
    auto motion= animations.at (step.slide);
    layer_device device (size,motion);
    QPainter painter;
    vector_slide_renderer renderer (painter,size,scene);
    renderer.begin (&device);
    renderer.set_zoom_factor (std_shrinkf, false);
    brush bg (effective_document_background (typeset.get_init_value ("bg-color")));
    renderer.set_background (bg);
    renderer.source_paint= [&] (const path& ip) { device.engine.source (ip); };
    typeset.paint_thumbnail_page (&renderer,target);
    renderer.end ();
    QJsonArray layers, frames, objects, links;
    auto records= device.engine.take ();
    if (!is_nil (step.title)) {
      records= {division_cover (typeset,step,size,1.0/unit,slide_brush_qcolor (bg),motion,records)};
      motion= {};
      scene.links.clear ();
    }
    for (const auto& rec: records) {
      QByteArray bytes;
      QBuffer output (&bytes);
      output.open (QIODevice::WriteOnly);
      QSvgGenerator svg;
      svg.setOutputDevice (&output);
      svg.setSize (size);
      svg.setViewBox (QRect (QPoint (),size));
      svg.setResolution (rec.picture.logicalDpiX ());
      QPainter vector (&svg);
      vector.drawPicture (0,0,rec.picture);
      vector.end ();
      QJsonArray owners;
      for (int n: rec.owners) owners.append (n);
      const auto r= rec.picture.boundingRect ();
      layers.append (QJsonObject {{"svg",QString::fromUtf8 (bytes)},{"owners",owners},
        {"bounds",QJsonArray {r.x (),r.y (),r.width (),r.height ()}}});
    }
    for (const auto& f: motion.frames)
      frames.append (QJsonObject {{"id",QString::fromStdString (f.id)},{"name",QString::fromStdString (f.name)},
                                  {"trigger",QString::fromStdString (f.trigger)}});
    for (const auto& o: motion.objects) {
      QJsonArray effects;
      for (const auto& e: o.effects)
        effects.append (QJsonObject {{"frame",QString::fromStdString (e.frame)},{"category",QString::fromStdString (e.category)},
          {"type",QString::fromStdString (e.type)},{"direction",QString::fromStdString (e.direction)},{"duration",e.duration}});
      objects.append (effects);
    }
    for (const auto& [r, name]: scene.links)
      links.append (QJsonObject {{"target",name},{"bounds",QJsonArray {r.x (),r.y (),r.width (),r.height ()}}});
    const auto& tr= motion.change;
    int red,green,blue,alpha;
    get_rgb_color (bg->get_color (),red,green,blue,alpha);
    pages.append (QJsonObject {{"width",size.width ()},{"height",size.height ()},
      {"background",QColor (red,green,blue,alpha).name (QColor::HexArgb)},{"layers",layers},
      {"frames",frames},{"objects",objects},{"links",links},{"transition",QJsonObject {
        {"type",QString::fromStdString (tr.type)},{"direction",QString::fromStdString (tr.direction)},{"duration",tr.duration}}}});
  }
  const QByteArray json= QJsonDocument (QJsonObject {{"version",1},{"outline",outline},{"pages",pages}})
    .toJson (QJsonDocument::Compact);
  const QByteArray packed= qCompress (json,6);
  QSaveFile out (destination);
  if (!out.open (QIODevice::WriteOnly) || out.write ("ATP1",4)!=4 ||
      out.write (packed)!=packed.size () || !out.commit ())
    throw std::runtime_error (out.errorString ().toStdString ());
}
