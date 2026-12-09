
/******************************************************************************
* MODULE     : qt_simple_widget.hpp
* DESCRIPTION: A widget containing a TeXmacs canvas.
* COPYRIGHT  : (C) 2008  Massimiliano Gubinelli
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef QT_SIMPLE_WIDGET_HPP
#define QT_SIMPLE_WIDGET_HPP

#include "hashset.hpp"
#include "basic_renderer.hpp"

#include "UI/Qt/Toolkit/qt_widget.hpp"
#include "Rendering/Pictures/native_ink.hpp"
#include "Math/Tools/native_commutative_diagram.hpp"
#include "UI/Qt/Widgets/QTMScrollView.hpp"
#include "UI/Qt/Widgets/QTMWidget.hpp"
#include "UI/Qt/Editor/QTMRenderService.hpp"

#include <cstdint>
#include <memory>
#include <mutex>

/*! A widget containing a TeXmacs canvas.
 
 This canvas can be used both for input or output of typesetted documents. 
 Editors (editor_rep), output-only widgets (box_widget_rep) and
 other classes are extensions to a "simple_widget", quite a misnomer...
 
 MEMORY POLICY: as usual, we give ownership of the QWidget to the caller of
 as_qwidget(), which in our case will be one of qt_tm_widget_rep or 
 qt_tm_embedded_rep. These will embed our QWidget in a QLayout who will reparent
 it to the QWidget using the layout (e.g. QTMWindow::centralWidget())
  */
class qt_simple_widget_rep: public qt_widget_rep {

    // We keep a pointer to ourselves to avoid accidental deletion by our own
    // QTMWidget, who keeps a smart pointer to us.
    // (not sure whether this works/is necessary, though)
  //qt_widget self;
  
  typedef struct t_slot_entry {
    int seq;
    slot_id id;
    blackbox val;
    t_slot_entry() : seq(-1), id (slot_id__LAST), val (blackbox()) { }
#if defined (__cplusplus) && __cplusplus < 201703L
    t_slot_entry(const t_slot_entry& other)
    : seq (other.seq), id (other.id), val (other.val) { };
#endif
    bool operator< (const t_slot_entry& b) const { return this->seq < b.seq; }
  } t_slot_entry;
  
  t_slot_entry sent_slots[slot_id__LAST];
  
  int sequencer;
  
  
public:
  qt_simple_widget_rep ();
  ~qt_simple_widget_rep ();
  
  virtual bool is_editor_widget ();
  virtual bool is_embedded_widget ();
  virtual void handle_get_size_hint (SI& w, SI& h);
  virtual void handle_notify_resize (SI w, SI h);
  virtual void handle_notify_resize (
    SI w, SI h, SI old_vy2, bool old_viewport_valid,
    std::uint64_t old_programmatic_scroll_generation,
    std::uint64_t old_user_scroll_generation) {
    (void) old_vy2;
    (void) old_viewport_valid;
    (void) old_programmatic_scroll_generation;
    (void) old_user_scroll_generation;
    handle_notify_resize (w, h);
  }
  virtual void handle_keypress (string key, time_t t);
  virtual void handle_text_input (string text, time_t t);
  virtual void handle_keyboard_focus (bool has_focus, time_t t);
  virtual bool try_keyboard_focus (bool has_focus, time_t t) {
    handle_keyboard_focus (has_focus, t);
    return true;
  }
  virtual void handle_cursor_blink (bool visible);
  virtual void handle_user_scroll (time_t t);
  virtual void handle_mouse (string kind, SI x, SI y, int mods, time_t t,
                             array<double> data= array<double> ());
  virtual bool handle_native_ink_hit (SI x, SI y,
                                      native_ink_preview_style& style);
  virtual bool handle_native_drawing_available ();
  virtual native_drawing_tool handle_native_drawing_tool ();
  virtual native_drawing_properties_snapshot handle_native_drawing_properties ();
  virtual bool handle_set_native_drawing_tool (native_drawing_tool tool);
  virtual bool handle_set_native_drawing_property (
    native_drawing_property property, std::uint64_t value);
  virtual std::vector<native_drawing_selection_box>
    handle_native_drawing_selection ();
  virtual bool handle_native_drawing_gesture (
    native_drawing_tool tool, native_drawing_shape shape,
    const native_ink_sample* samples,
    std::size_t count);
  virtual bool handle_native_drawing_recognition_request (
    const native_ink_sample* samples, std::size_t count);
  virtual bool handle_native_drawing_transform (
    native_drawing_transform transform,
    const native_ink_sample* samples, std::size_t count);
  virtual bool handle_native_drawing_insert_space (
    bool horizontal, const native_ink_sample* samples, std::size_t count);
  virtual bool handle_native_drawing_trim ();
  virtual bool handle_commutative_diagram_action (
    native_cd_action action, string first= "", string second= "");
  virtual bool handle_native_ink_stroke (const native_ink_sample* samples,
                                         std::size_t count);
  virtual bool handle_wheel_capture ();
  virtual bool handle_overlay_wheel_capture () { return false; }
  virtual double handle_get_zoom_factor ();
  virtual void handle_zoom_by (bool zoom_in, double amount);
  virtual void handle_change_zoom_factor (double zoom);
  virtual void handle_set_zoom_factor (double zoom);
  virtual void handle_device_pixel_ratio_changed ();
  virtual bool handle_activate_owning_view ();
  virtual void handle_clear (renderer win, SI x1, SI y1, SI x2, SI y2);
  virtual void handle_repaint (renderer win, SI x1, SI y1, SI x2, SI y2);
  virtual void handle_post_repaint (bool painted);
  virtual void drain_external_effects ();
  virtual void handle_render_connection_ready (
    athena_resource_id connection_id);
  
    ////////////////////// Handling of TeXmacs' messages
  
  void save_send_slot (slot s, blackbox val);
  void reapply_sent_slots();
  virtual void      send (slot s, blackbox val);
  virtual blackbox query (slot s, int type_id);
  virtual widget    read (slot s, blackbox index);
  
    ////////////////////// Qt semantics of abstract texmacs widgets

  virtual QAction* as_qaction();
  virtual QWidget* as_qwidget(QWidget* parent_widget);
  
    ////////////////////// Qt widget counterparts

  QTMWidget*         canvas () { return qobject_cast<QTMWidget*> (qwid); }
  QTMScrollView* scrollarea () { return qobject_cast<QTMScrollView*> (qwid); }

    ////////////////////// backing store management

  static void repaint_all (); // called by qt_gui_rep::update()

  void reset_all() {
    if (backingPixmap == NULL) return;
    backing_pos = QPoint(); // reset the origin
    backing_physical_pos = QPoint();
    *backingPixmap = QPixmap(); // reset the backing store
    invalidate_all(); // invalidate the whole canvas
  }

protected:
  
  static hashset<pointer> all_widgets;
  rectangles   invalid_regions;
  QPixmap*     backingPixmap;  
  QPoint       backing_pos;
  QPoint       backing_physical_pos;
  bool         backing_valid;

  void invalidate_rect (int x1, int y1, int x2, int y2,
                        bool widen_fractional_text= true);
  void invalidate_render_rect (renderer ren, SI x1, SI y1, SI x2, SI y2);
  void invalidate_all ();
  bool is_invalid ();
  void repaint_invalid_regions ();
  basic_renderer get_renderer();
  
  
  friend class QTMWidget;

private:
  std::mutex render_connection_lock;
  std::shared_ptr<QTMRenderConnection> render_connection;
};

inline qt_simple_widget_rep* concrete_simple_widget (qt_widget w) {
  return static_cast<qt_simple_widget_rep*>(w.rep); 
}

inline qt_simple_widget_rep* concrete_simple_widget (widget w) {
  return static_cast<qt_simple_widget_rep*>(w.rep);
}

bool qt_widget_global_position (widget w, SI x, SI y, SI& gx, SI& gy);

// Export for TeXmacs' use
typedef qt_simple_widget_rep simple_widget_rep;

#endif // defined QT_SIMPLE_WIDGET_HPP
