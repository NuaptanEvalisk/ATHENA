// Standalone ATHENA Player. No editor, vault, preference or plugin runtime.
// GPL-3.0-or-later.
#include "deck.hpp"
#include "presenter.hpp"
#include <QApplication>
#include <QBuffer>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVariantAnimation>
#include <algorithm>
#include <cmath>

namespace {
QRectF fit(QSize src,QSize dst) {
  QSizeF s=QSizeF(src).scaled(QSizeF(dst),Qt::KeepAspectRatio);
  return {(dst.width()-s.width())/2,(dst.height()-s.height())/2,s.width(),s.height()};
}
class Playback final: public QWidget {
  PlayerDeck deck;
  int page=0,step=0,elapsed=-1;
  bool black=false,finished=false,transition=false,paused=false;
  qreal progress=0;
  QPointF pointer{-1,-1};
  QElapsedTimer clock;
  qint64 accumulated=0;
  QVariantAnimation anim;
  QImage previous,incoming;
  PlayerPresenter remote;
  QTimer statusTimer;
  quint64 revision=0;
  QByteArray currentPNG,nextPNG;
  PlayerPage& slide(){return deck.pages[page];}
  void drawPage(QPainter& p,QRectF dst,const PlayerPage& s,int completed,int ms) {
    p.save(); p.setClipRect(dst,Qt::IntersectClip); p.fillRect(dst,s.background);
    p.translate(dst.topLeft()); p.scale(dst.width()/s.scene->size.width(),dst.height()/s.scene->size.height());
    auto states=s.timeline->state(completed,ms);
    for(size_t i=0;i<states.size();++i) if(states[i].opacity>0) {
      p.save(); p.setOpacity(p.opacity()*states[i].opacity);
      p.setWorldTransform(states[i].transform,true);
      s.artwork[i]->render(&p,QRectF(QPointF(),s.scene->size)); p.restore();
    }
    p.restore();
  }
  QImage raster(int n,QSize size,int completed,int ms) {
    QImage img(size,QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::black); QPainter p(&img); drawPage(p,fit(deck.pages[n].scene->size,size),deck.pages[n],completed,ms);
    return img;
  }
  QByteArray preview(int n,int completed,int ms) {
    auto img=raster(n,QSize(420,236),completed,ms); QByteArray data; QBuffer out(&data);
    out.open(QIODevice::WriteOnly); img.save(&out,"PNG"); return data;
  }
  void publish(bool images=false) {
    if(!statusTimer.isActive())return;
    if(images){
      ++revision;
      currentPNG=black||finished?QByteArray():preview(page,step,elapsed);
      nextPNG=page+1<int(deck.pages.size())?preview(page+1,0,-1):QByteArray();
    }
    remote.publish({{"active",true},{"page",page+1},{"count",int(deck.pages.size())},{"black",black},
      {"finished",finished},{"timerPaused",paused},{"elapsedSeconds",(accumulated+(paused?0:clock.elapsed()))/1000},
      {"revision",QString::number(revision)},{"hasCurrent",!currentPNG.isEmpty()},{"hasNext",!nextPNG.isEmpty()}},currentPNG,nextPNG);
  }
  void refresh(){update();publish(true);}
  void play(int duration){anim.stop();anim.setDuration(std::max(1,duration));anim.setStartValue(0.);anim.setEndValue(1.);anim.start();}
  void batch() {
    if(step>=int(slide().timeline->batches().size()))return;
    elapsed=0; play(slide().timeline->batches()[step].duration);
  }
  void automatic(){auto& b=slide().timeline->batches();if(step==0 && !b.empty() && b[0].automatic)batch();}
  void go(int n,bool back=false,bool animate=true) {
    if(n<0 || n>=int(deck.pages.size()))return;
    anim.stop();
    const auto& tr=deck.pages[n].scene->motion.change;
    transition=animate && n!=page && tr.type!="none" && tr.duration>0;
    if(transition)previous=raster(page,size().expandedTo(QSize(1,1)),step,elapsed);
    page=n;step=back?int(slide().timeline->batches().size()):0;
    elapsed=-1;finished=black=false;progress=0;
    incoming=transition && tr.type=="fade"?raster(page,previous.size(),step,elapsed):QImage();
    if(transition)play(tr.duration);else if(!back)automatic();
    refresh();
  }
  void action(const QString& cmd,const QJsonObject& a={}) {
    if(cmd=="end"){close();return;}
    if(cmd=="black"){black=!black;refresh();return;}
    if(cmd=="pointer" || cmd=="pointer-hide"){
      pointer=cmd=="pointer"?QPointF(std::clamp(a["x"].toDouble(),0.,1.),std::clamp(a["y"].toDouble(),0.,1.)):QPointF(-1,-1);
      update();return;
    }
    if(cmd=="timer-reset"){accumulated=0;clock.restart();publish();return;}
    if(cmd=="timer-pause"){if(!paused)accumulated+=clock.elapsed();else clock.restart();paused=!paused;publish();return;}
    if(cmd=="jump"){go(a["page"].toInt()-1);return;}
    if(cmd=="first"||cmd=="start"){go(0);return;}
    if(cmd=="last"){go(int(deck.pages.size())-1);return;}
    if(cmd!="next" && cmd!="previous")return;
    if(black){black=false;refresh();return;}
    if(transition){anim.stop();transition=false;previous={};incoming={};automatic();refresh();return;}
    if(cmd=="previous"){
      if(finished){finished=false;refresh();return;}
      if(elapsed>=0){anim.stop();elapsed=-1;}
      else if(step>0)--step;else {go(page-1,true,false);return;}
      refresh();return;
    }
    if(finished){close();return;}
    if(elapsed>=0){anim.stop();++step;elapsed=-1;refresh();return;}
    if(step<int(slide().timeline->batches().size())){batch();return;}
    if(page+1<int(deck.pages.size()))go(page+1);
    else {finished=true;refresh();}
  }
  void connectPhone(){
    try {
      auto urls=remote.start(); statusTimer.start(); publish(true);
      QMessageBox::information(this,tr("Connect presenter"),urls);
    }catch(const std::exception& e){QMessageBox::warning(this,tr("Presenter"),QString::fromUtf8(e.what()));}
  }
public:
  Playback(PlayerDeck d,QString name):deck(std::move(d)),remote(this,[this](const auto& c,const auto& a){action(c,a);}) {
    setAttribute(Qt::WA_DeleteOnClose);setWindowTitle(name+" | ATHENA Player");resize(1024,640);clock.start();
    statusTimer.setInterval(1000);connect(&statusTimer,&QTimer::timeout,this,[this]{publish();});
    connect(&anim,&QVariantAnimation::valueChanged,this,[this](const QVariant& v){
      progress=v.toDouble();if(!transition)elapsed=qRound(progress*anim.duration());update();
    });
    connect(&anim,&QVariantAnimation::finished,this,[this]{
      if(transition){transition=false;previous={};incoming={};automatic();}
      else{++step;elapsed=-1;}
      refresh();
    });
    QTimer::singleShot(0,this,[this]{automatic();});
  }
protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);p.fillRect(rect(),Qt::black);if(black || finished)return;
    QRectF dst=fit(slide().scene->size,size());
    auto draw=[&]{drawPage(p,dst,slide(),step,elapsed);};
    if(!transition)draw();
    else {
      const auto& t=slide().scene->motion.change;
      const bool vert=t.direction=="up" || t.direction=="down";
      qreal sign=t.direction=="left" || t.direction=="up"?-1:1;
      if(t.type=="fade"){p.drawImage(rect(),previous);p.setOpacity(progress);p.drawImage(rect(),incoming);p.setOpacity(1);}
      else if(t.type=="cube"){
        // Perspective projection of two adjacent unit-cube faces.
        const qreal a=progress*1.5707963267948966, c=std::cos(a), s=std::sin(a);
        auto point=[&](qreal u,qreal v,qreal z) {
          qreal x=c*u+sign*s*z,y=-sign*s*u+c*z;
          qreal perspective=3/(4-y);
          return vert?QPointF(width()*(1+v*perspective)/2,height()*(1+x*perspective)/2):
                      QPointF(width()*(1+x*perspective)/2,height()*(1+v*perspective)/2);
        };
        auto face=[&](bool next){
          QPolygonF src,des;
          for(auto uv:{QPointF(-1,-1),QPointF(1,-1),QPointF(1,1),QPointF(-1,1)}){
            qreal u=vert?uv.y():uv.x(),v=vert?uv.x():uv.y();
            src<<QPointF((uv.x()+1)*width()/2,(uv.y()+1)*height()/2);
            des<<(next?point(-sign,v,sign*u):point(u,v,1));
          }
          QTransform tx;if(QTransform::quadToQuad(src,des,tx)){
            p.save();p.setTransform(tx);if(next)draw();else p.drawImage(rect(),previous);p.restore();
          }
        };
        face(false);face(true);
      } else {
        QPointF delta=vert?QPointF(0,sign*height()):QPointF(sign*width(),0);
        p.save();p.translate(delta*progress);p.drawImage(rect(),previous);p.translate(-delta);draw();p.restore();
      }
    }
    if(pointer.x()>=0){p.setBrush(Qt::red);p.setPen(Qt::white);p.drawEllipse(dst.topLeft()+QPointF(pointer.x()*dst.width(),pointer.y()*dst.height()),5,5);}
  }
  void keyPressEvent(QKeyEvent* e) override {
    switch(e->key()){
      case Qt::Key_Escape:close();break;
      case Qt::Key_Right:case Qt::Key_Down:case Qt::Key_PageDown:case Qt::Key_Space:case Qt::Key_Return:action("next");break;
      case Qt::Key_Left:case Qt::Key_Up:case Qt::Key_PageUp:case Qt::Key_Backspace:action("previous");break;
      case Qt::Key_Home:action("first");break;case Qt::Key_End:action("last");break;case Qt::Key_B:action("black");break;
      case Qt::Key_F11:isFullScreen()?showNormal():showFullScreen();break;default:QWidget::keyPressEvent(e);
    }
  }
  void mousePressEvent(QMouseEvent* e) override {
    if(e->button()!=Qt::LeftButton)return;
    auto dst=fit(slide().scene->size,size());auto at=e->position()-dst.topLeft();
    at*=slide().scene->size.width()/dst.width();
    for(auto& [r,target]:slide().scene->links)if(!black && !finished && r.contains(at) && deck.targets.contains(target)){go(deck.targets[target]);return;}
    action("next");
  }
  void contextMenuEvent(QContextMenuEvent* e) override {
    QMenu menu(this);
    menu.addAction(tr("Previous"),this,[this]{action("previous");});
    menu.addAction(tr("Next"),this,[this]{action("next");});
    auto* sections=menu.addMenu(tr("Go to section"));sections->setEnabled(!deck.sections.isEmpty());
    for(const auto& [name,n]:deck.sections) sections->addAction(name,this,[this,n]{go(n);});
    menu.addAction(tr("Connect presenter..."),this,[this]{connectPhone();});
    menu.addAction(tr("End slideshow"),this,&QWidget::close);
    menu.exec(e->globalPos());
  }
};
}
int main(int argc,char** argv){
  QApplication app(argc,argv);app.setApplicationName("ATHENA Player");
  QWidget launcher;launcher.setWindowTitle("ATHENA Player");
  QFormLayout form(&launcher);
  QLineEdit file;QPushButton browse(QObject::tr("Browse..."));QHBoxLayout files;
  files.addWidget(&file);files.addWidget(&browse);form.addRow(QObject::tr("Slideshow:"),&files);
  QComboBox display;display.addItems({QObject::tr("Full screen"),QObject::tr("Window")});
  form.addRow(QObject::tr("Playback:"),&display);QPushButton play(QObject::tr("Play"));form.addRow(&play);
  QObject::connect(&browse,&QPushButton::clicked,&launcher,[&]{
    auto path=QFileDialog::getOpenFileName(&launcher,QObject::tr("Open slideshow"),file.text(),"ATHENA Player (*.atp)");
    if(!path.isEmpty())file.setText(path);
  });
  QObject::connect(&play,&QPushButton::clicked,&launcher,[&]{
    try {
      auto* p=new Playback(PlayerDeck::open(file.text()),QFileInfo(file.text()).completeBaseName());
      QObject::connect(p,&QObject::destroyed,&launcher,&QWidget::show);
      if(display.currentIndex()==0)p->showFullScreen();else p->show();launcher.hide();
    } catch(const std::exception& ex){QMessageBox::warning(&launcher,QObject::tr("Open slideshow"),QString::fromUtf8(ex.what()));}
  });
  QObject::connect(&file,&QLineEdit::textChanged,&launcher,[&]{play.setEnabled(!file.text().isEmpty());});
  play.setEnabled(false);
  if(app.arguments().size()>1)file.setText(app.arguments()[1]);
  launcher.resize(480,140);launcher.show();return app.exec();
}
