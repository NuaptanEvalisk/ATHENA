// The phone uses exactly the packaged ATHENA Presenter PWA and HTTP contract.
#include "presenter.hpp"
#include "tls/helper.hpp"
#include <httplib.h>
#include <QFile>
#include <QJsonDocument>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QSet>
#include <QUuid>
#include <QUrl>
#include <mutex>
#include <thread>

namespace {
using Req=httplib::Request;
using Res=httplib::Response;
void json(Res& r,const QJsonObject& obj,int code=200) {
  r.status=code; r.set_content(QJsonDocument(obj).toJson(QJsonDocument::Compact).toStdString(),"application/json");
}
QString cookie(const Req& r) {
  for (auto item: QByteArray::fromStdString(r.get_header_value("Cookie")).split(';'))
    if (item.trimmed().startsWith("atp_device=")) return QString::fromLatin1(item.trimmed().mid(11));
  return {};
}
}
struct PlayerPresenter::Impl {
  QWidget* window;
  Handler action;
  httplib::Server http;
  std::thread loop;
  std::mutex lock;
  QString token,pending,denied,url;
  QString httpsOrigin;
  QProcess relay;
  int publicPort=0;
  QSet<QString> hosts;
  QJsonObject status;
  QByteArray current,next;
  Impl(QWidget* w,Handler f):window(w),action(std::move(f)) {}
};
PlayerPresenter::PlayerPresenter(QWidget* w,Handler h):QObject(w),d(std::make_unique<Impl>(w,std::move(h))) {}
PlayerPresenter::~PlayerPresenter() {
  if (d->relay.state()!=QProcess::NotRunning) {
    d->relay.closeWriteChannel(); d->relay.waitForFinished();
  }
  d->http.stop(); if(d->loop.joinable()) d->loop.join();
}
void PlayerPresenter::publish(const QJsonObject& state,QByteArray current,QByteArray next) {
  std::lock_guard guard(d->lock);
  d->status=state; d->current=std::move(current); d->next=std::move(next);
}
QString PlayerPresenter::start() {
  auto lanUrls=[this] {
    QStringList urls;
    for(const auto& addr:QNetworkInterface::allAddresses())
      if(addr.protocol()==QAbstractSocket::IPv4Protocol && !addr.isLoopback())
        urls.append("https://"+addr.toString()+":"+QString::number(d->publicPort)+"/");
    if(urls.isEmpty()) urls.append("https://127.0.0.1:"+QString::number(d->publicPort)+"/");
    return urls.join("\n")+"\n\nPresenter CA: "+presenterRootCertificate();
  };
  if(d->publicPort) return lanUrls();
  if(!d->url.isEmpty()) return d->url;
  auto& http=d->http;
  const QString origin=qEnvironmentVariable("ATHENA_PRESENTER_HTTPS_ORIGIN");
  if(!origin.isEmpty()) {
    const QUrl u(origin,QUrl::StrictMode);
    if(!u.isValid() || u.scheme()!="https" || u.host().isEmpty() || !u.userInfo().isEmpty() ||
       u.hasQuery() || u.hasFragment() || (!u.path().isEmpty() && u.path()!="/"))
      throw std::runtime_error("ATHENA_PRESENTER_HTTPS_ORIGIN must be an HTTPS origin");
    QUrl canonical=u;
    if(canonical.port()==443) canonical.setPort(-1);
    d->httpsOrigin=canonical.adjusted(QUrl::RemovePath).toString(QUrl::FullyEncoded);
    if(!http.bind_to_port("127.0.0.1",48726))
      throw std::runtime_error("Cannot listen on 127.0.0.1:48726 for the HTTPS proxy");
    d->hosts.insert(QUrl(d->httpsOrigin).authority(QUrl::FullyEncoded));
    d->url=d->httpsOrigin+"/";
  } else {
    int port=http.bind_to_any_port("127.0.0.1");
    if(port<=0) throw std::runtime_error("Cannot listen for the presenter");
    startPresenterTls(d->relay,"serve",{QString::number(port)});
    if(!d->relay.waitForReadyRead() || !(d->publicPort=d->relay.readLine().trimmed().toInt())) {
      auto error=d->relay.readAllStandardError();
      http.stop();
      throw std::runtime_error(error.isEmpty()?d->relay.errorString().toStdString():error.toStdString());
    }
    QString host="127.0.0.1:"+QString::number(port);
    d->hosts.insert(host);
    d->httpsOrigin="https://"+host;
    d->url=lanUrls();
  }
  http.set_payload_max_length(4096);
  http.new_task_queue=[] { return new httplib::ThreadPool(4); };
  http.set_default_headers({{"Cache-Control","no-store"},{"X-Content-Type-Options","nosniff"},
    {"Content-Security-Policy","default-src 'self'; object-src 'none'; frame-ancestors 'none'"}});
  http.set_pre_routing_handler([this](const Req& r,Res& res) {
    using R=httplib::Server::HandlerResponse;
    const auto host=QString::fromStdString(r.get_header_value("Host"));
    const auto origin=r.get_header_value("Origin");
    if(!d->hosts.contains(host) || (r.method=="POST" && (r.get_header_value("X-Athena-Presenter")!="1" ||
        (!origin.empty() && origin!=(d->httpsOrigin.isEmpty()?"http://"+host:d->httpsOrigin).toStdString())))) {
      res.status=403; return R::Handled;
    }
    return R::Unhandled;
  });
  http.Get(R"(/(?:index\.html|app\.js|app\.css|service-worker\.js|manifest\.webmanifest|logo\.svg|icon-(?:192|512)\.png)?)",
    [](const Req& r,Res& res) {
      auto path=QString::fromStdString(r.path); if(path=="/") path="/index.html";
      QFile f(":/presenter"+path); if(!f.open(QIODevice::ReadOnly)){ res.status=404; return; }
      const char* mime=path.endsWith(".js")?"text/javascript":path.endsWith(".css")?"text/css":
        path.endsWith(".html")?"text/html":path.endsWith(".svg")?"image/svg+xml":
        path.endsWith(".png")?"image/png":"application/manifest+json";
      res.set_content(f.readAll().toStdString(),mime);
    });
  http.Post("/api/connect",[this](const Req& r,Res& res) {
    std::lock_guard guard(d->lock);
    const auto id=cookie(r);
    if(!id.isEmpty() && id==d->token){ json(res,{{"state","approved"}}); return; }
    if(!d->pending.isEmpty()){
      if(id==d->pending) json(res,{{"state","pending"}});
      else json(res,{{"error","Controller awaiting approval"}},409);
      return;
    }
    d->pending=QUuid::createUuid().toString(QUuid::WithoutBraces);
    res.set_header("Set-Cookie",("atp_device="+d->pending+"; Path=/; HttpOnly; SameSite=Strict; Secure").toStdString());
    json(res,{{"state","pending"}});
    const auto peer=d->publicPort?r.get_header_value("X-Athena-Presenter-Peer"):r.remote_addr;
    QMetaObject::invokeMethod(this,[this,ip=QString::fromStdString(peer)] {
      auto* prompt=new QMessageBox(QMessageBox::Question,tr("ATHENA Presenter"),
        tr("Allow %1 to control playback?").arg(ip),QMessageBox::Yes|QMessageBox::No,d->window);
      prompt->setDefaultButton(QMessageBox::No); prompt->setAttribute(Qt::WA_DeleteOnClose);
      connect(prompt,&QDialog::finished,this,[this](int result){
        std::lock_guard guard(d->lock);
        (result==QMessageBox::Yes ? d->token : d->denied)=d->pending;
        d->pending.clear();
      });
      prompt->open();
    },Qt::QueuedConnection);
  });
  http.Get(R"(/api/(status|current\.png|next\.png))",[this](const Req& r,Res& res) {
    std::lock_guard guard(d->lock);
    const auto id=cookie(r);
    if(!id.isEmpty() && id==d->pending){json(res,{{"state","pending"}});return;}
    if(!id.isEmpty() && id==d->denied){json(res,{{"state","denied"}});return;}
    if(id.isEmpty() || id!=d->token){res.status=401;return;}
    if(r.path=="/api/status"){json(res,d->status);return;}
    auto& bytes=r.path=="/api/current.png"?d->current:d->next;
    if(bytes.isEmpty()){res.status=404;return;}
    res.set_content(bytes.toStdString(),"image/png");
  });
  http.Post("/api/action",[this](const Req& r,Res& res) {
    std::lock_guard guard(d->lock);
    if(d->token.isEmpty() || cookie(r)!=d->token){res.status=403;return;}
    auto a=QJsonDocument::fromJson(QByteArray::fromStdString(r.body)).object();
    auto cmd=a["command"].toString();
    static const QSet<QString> allowed={"next","previous","jump","first","last","black","end","start","pointer","pointer-hide","timer-reset","timer-pause"};
    if(!allowed.contains(cmd)){res.status=400;return;}
    QMetaObject::invokeMethod(this,[this,cmd,a]{d->action(cmd,a);},Qt::QueuedConnection);
    json(res,{},202);
  });
  d->loop=std::thread([this]{d->http.listen_after_bind();});
  return d->url;
}
