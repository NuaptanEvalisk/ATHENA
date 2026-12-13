// Desktop configuration and lifetime of one external AUDMAP bridge.
#pragma once
#include "Services/AUDMAP/audmap_server.hpp"
#include "Services/AUDMAP/identity.hpp"
#include "UI/Qt/Integrations/QTMMcpPermissions.hpp"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#ifdef __linux__
#include <sys/prctl.h>
#include <signal.h>
#include <unistd.h>
#endif

class QTMMcpProfile final: public QObject {
  using grant=athena::interop::connection_grant;
  const bool tunnel;
  QSettings settings;
  QProcess process;
  QString endpoint, status="Stopped", bearer;
  QByteArray recentOutput;
  QTemporaryDir privateDir;
  std::optional<grant> active;
  std::string publicKey;
  std::function<void(std::string)> revoke;
  QString modeName () const { return tunnel ? "Tunnel" : "Local"; }
  void withdraw () {
    active.reset ();
    if (!publicKey.empty ()) revoke(publicKey);
  }
  static grant policy (const QString& mode,const QString& prefixes,const QString& commands,int confirmation) {
    using namespace athena::interop;
    grant g(confirmation==0 ? trust_mode::full_access : confirmation==1 ?
            trust_mode::confirm_operations : trust_mode::confirm_requests);
    g.entries.policy=mode=="Allow listed" ? entry_policy::mode::allow :
                     mode=="Deny listed" ? entry_policy::mode::deny : entry_policy::mode::unrestricted;
    for (const auto& line: prefixes.split('\n',Qt::SkipEmptyParts))
      if (!line.trimmed().isEmpty()) g.entries.add(line.trimmed().toStdString());
    g.capabilities["*"]={true,false,{}};
    const auto grants=QTMMcpPermissions::parse(commands);
    for (auto it=grants.cbegin();it!=grants.cend();++it) {
      if (it.key()=="*") throw std::invalid_argument("Specify a resource type, not *");
      athena::interop::capability_mask mask;
      mask.enforced=true;
      for (const auto& word: it.value()) {
        if (word=="*") mask.enforced=false;
        else mask.commands.insert(word.toStdString());
      }
      g.capabilities[it.key().toStdString()]=std::move(mask);
    }
    return g;
  }
  QString defaultCommands () const {
    return "root inspect get\nbuffer inspect get context\n"
           "slideshow inspect get\nrehearsal inspect get summary\n"
           "rehearsal-slide inspect get\nrehearsal-visit inspect get\n"
           "document inspect get get_latex get_html\nnode inspect get get_latex get_html";
  }
  void start () {
    try {
      auto g=policy(settings.value("entryMode","Allow listed").toString(),
        settings.value("prefixes","@/buffers/@/").toString(),
        settings.value("commands",defaultCommands()).toString(),settings.value("confirmation",1).toInt());
      const QString target=settings.value("target").toString();
      QStringList args={"--audmap-endpoint",target.isEmpty()?endpoint:target,
        "--port",settings.value("port",tunnel?48728:48727).toString()};
      if (!privateDir.isValid()) throw std::runtime_error("Cannot create private MCP identity directory");
      auto identity=privateDir.filePath("identity.json");
      const auto next=athena::interop::load_client_identity(identity.toStdString());
      args << "--identity" << identity;
      if (tunnel) {
        auto id=settings.value("tunnelId").toString();
        if (id.isEmpty()) throw std::invalid_argument("Enter an OpenAI Tunnel ID");
        if (settings.value("runtimeKey").toString().isEmpty()) throw std::invalid_argument("Enter the Tunnel runtime API key");
        args << "--tunnel-id" << id;
      }
      stop();
      publicKey=next.public_key;
      active=std::move(g);
      bearer=QUuid::createUuid().toString(QUuid::Id128);
      auto env=QProcessEnvironment::systemEnvironment();
      env.insert("ATHENA_MCP_TOKEN",bearer);
      env.remove("CONTROL_PLANE_API_KEY");
      if (tunnel) env.insert("CONTROL_PLANE_API_KEY",settings.value("runtimeKey").toString());
      process.setProcessEnvironment(env);
      recentOutput.clear();
      status="Starting";
      process.start(QCoreApplication::applicationDirPath()+"/athena-mcp",args);
      process.closeWriteChannel();
    } catch (const std::exception& e) { status=QString::fromUtf8(e.what()); }
  }
public:
  QTMMcpProfile(bool remote,QString path,QString descriptor,std::function<void(std::string)> disconnect):
    tunnel(remote),settings(path,QSettings::IniFormat),endpoint(descriptor),revoke(std::move(disconnect)) {
    settings.beginGroup(modeName());
    process.setProcessChannelMode(QProcess::MergedChannels);
#ifdef __linux__
    const auto parent=getpid();
    process.setChildProcessModifier([parent]{if(prctl(PR_SET_PDEATHSIG,SIGKILL)||getppid()!=parent) _exit(1);});
#endif
    connect(&process,&QProcess::readyRead,this,[this]{
      recentOutput=(recentOutput+process.readAll()).right(4096);
      status=QString::fromUtf8(recentOutput).trimmed().section('\n',-1);
    });
    connect(&process,&QProcess::errorOccurred,this,[this]{status=process.errorString();withdraw();});
    connect(&process,&QProcess::finished,this,[this](int code){
      withdraw();
      recentOutput=(recentOutput+process.readAll()).right(4096);
      status=QString("Stopped (%1): %2").arg(code).arg(recentOutput.isEmpty()?process.errorString():QString::fromUtf8(recentOutput).trimmed());
    });
    if (settings.value("autostart",false).toBool()) QTimer::singleShot(0,this,[this]{start();});
  }
  ~QTMMcpProfile() {stop();}
  void stop() {
    withdraw();
    if(process.state()!=QProcess::NotRunning){process.kill();process.waitForFinished();}
    bearer.clear();status="Stopped";
  }
  bool authorize(const std::string& key,std::optional<grant>& result) const {
    if(publicKey.empty() || key!=publicKey) return false;
    result=active;return true;
  }
  QWidget* pane() {
    auto* page=new QWidget;
    auto* layout=new QVBoxLayout(page);
    layout->setContentsMargins(24,18,24,18);
    layout->setSpacing(16);
    auto section=[&](const QString& title){
      auto* group=new QGroupBox(title,page);
      layout->addWidget(group);
      auto* form=new QFormLayout(group);
      form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
      form->setRowWrapPolicy(QFormLayout::WrapLongRows);
      return form;
    };
    auto* form=section(tunnel?"OpenAI Secure MCP Tunnel":"Local MCP connection");
    auto field=[&](QString label,QString name,QString def={}) {
      auto* w=new QLineEdit(settings.value(name,def).toString());form->addRow(label,w);return w;
    };
    auto* target=field("Target AUDMAP descriptor:","target");
    target->setPlaceholderText(endpoint);
    auto* port=new QSpinBox;port->setRange(1,65535);port->setValue(settings.value("port",tunnel?48728:48727).toInt());form->addRow("Loopback port:",port);
    if(!tunnel){
      auto* url=new QLineEdit;url->setReadOnly(true);
      auto showUrl=[url](int p){url->setText(QString("http://127.0.0.1:%1/mcp").arg(p));};
      showUrl(port->value());connect(port,&QSpinBox::valueChanged,page,showUrl);
      form->addRow("MCP server URL:",url);
    }
    QLineEdit *id=nullptr,*key=nullptr;
    if(tunnel){
      id=field("OpenAI Tunnel ID:","tunnelId");
      key=field("Runtime API key:","runtimeKey");
    }
    form=section("AUDMAP access on this ATHENA instance");
    auto* mode=new QComboBox;mode->addItems({"Allow listed","Deny listed","Unrestricted"});
    mode->setCurrentText(settings.value("entryMode","Allow listed").toString());form->addRow("AUDM entry policy:",mode);
    auto* heads=new QPlainTextEdit(settings.value("prefixes","@/buffers/@/").toString());
    heads->setMaximumHeight(110);form->addRow("Entry prefixes (one per line):",heads);
    auto* trust=new QComboBox;trust->addItems({"No additional confirmation","Confirm operations","Confirm requests and operations"});
    trust->setCurrentIndex(settings.value("confirmation",1).toInt());form->addRow("Confirmation:",trust);
    auto* commands=new QTMMcpPermissions(settings.value("commands",defaultCommands()).toString());
    section("Resource permissions")->addRow(commands);
    form=section("Bridge");
    auto* automatic=new QCheckBox("Start with ATHENA");automatic->setChecked(settings.value("autostart",false).toBool());form->addRow(automatic);
    auto* buttons=new QHBoxLayout;
    auto* apply=new QPushButton("Apply and start");auto* halt=new QPushButton("Stop");auto* copy=new QPushButton("Copy bearer token");
    buttons->addWidget(apply);buttons->addWidget(halt);if(!tunnel) buttons->addWidget(copy);else delete copy;
    form->addRow(buttons);
    auto* report=new QLabel;report->setTextFormat(Qt::PlainText);report->setWordWrap(true);report->setTextInteractionFlags(Qt::TextSelectableByMouse);form->addRow("Status:",report);
    auto* timer=new QTimer(page);connect(timer,&QTimer::timeout,page,[this,report]{report->setText(status);});timer->start(400);
    if(!tunnel)connect(copy,&QPushButton::clicked,page,[this]{if(active) QApplication::clipboard()->setText(bearer);});
    connect(halt,&QPushButton::clicked,page,[this,automatic]{stop();automatic->setChecked(false);settings.setValue("autostart",false);});
    connect(apply,&QPushButton::clicked,page,[=,this]{
      const auto grants=commands->encoded();
      try {policy(mode->currentText(),heads->toPlainText(),grants,trust->currentIndex());}
      catch(const std::exception& e){status=QString::fromUtf8(e.what());return;}
      settings.setValue("target",target->text().trimmed());settings.setValue("port",port->value());
      settings.setValue("entryMode",mode->currentText());settings.setValue("prefixes",heads->toPlainText());
      settings.setValue("commands",grants);settings.setValue("confirmation",trust->currentIndex());
      settings.setValue("autostart",automatic->isChecked());
      if(tunnel){settings.setValue("tunnelId",id->text().trimmed());settings.setValue("runtimeKey",key->text().trimmed());}
      start();
    });
    layout->addStretch();
    return page;
  }
};
