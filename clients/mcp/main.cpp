// Standalone MCP transport for the public AUDMAP C++ SDK.
#include <athena/audmap/client.hpp>
#include <mcp_server.h>
#include "manual.hpp"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <QUuid>
#include <atomic>
#include <charconv>
#include <csignal>
#include <iostream>
#include <map>
#ifdef __linux__
#include <sys/prctl.h>
#include <unistd.h>
#endif

using json = nlohmann::json;
namespace api = athena::audmap;
using namespace std::chrono_literals;
#ifdef __linux__
std::string tunnel_secret (const std::string&, const std::string&);
#endif
namespace {
volatile std::sig_atomic_t stopping = 0;
void stop_signal (int) { stopping = 1; }
json text (std::string s) { return json::array ({{{"type","text"},{"text",std::move (s)}}}); }
api::id id (const json& j) {
  if (j.is_number_unsigned ()) return j.get<api::id> ();
  const auto& s = j.get_ref<const std::string&> ();
  api::id n;
  const auto r = std::from_chars (s.data (), s.data ()+s.size (), n);
  if (r.ec != std::errc () || r.ptr != s.data ()+s.size () || !n)
    throw std::invalid_argument ("Expected positive decimal ID");
  return n;
}

struct bridge {
  using clock = std::chrono::steady_clock;
  static constexpr auto idle_timeout = 30min;
  struct ticket_entry {
    api::pending_request resolution;
    clock::time_point last_used;
  };
  api::client client;
  std::mutex mutex;
  // An MCP transport session can end between two actions on one AUDMAP ticket.
  std::map<std::string,ticket_entry> tickets;
  explicit bridge (api::options config): client (std::move (config)) {}
  void expire_idle () {
    std::lock_guard guard (mutex);
    const auto cutoff = clock::now ()-idle_timeout;
    for (auto it=tickets.begin (); it!=tickets.end ();) {
      if (it->second.last_used>cutoff) { ++it; continue; }
      const auto& r=it->second.resolution;
      if (r.result.wait_for (0ms)==std::future_status::ready) client.finish (r.ticket);
      else client.cancel (r.ticket);
      it=tickets.erase (it);
    }
  }
  json action (const json& p) {
    const auto verb = p.at ("action").get<std::string> ();
    const auto timeout = p.value ("wait_ms", 10000);
    if (timeout < 0 || timeout > 60000) throw std::invalid_argument ("wait_ms must be 0..60000");
    api::pending_request r;
    std::string ticket;
    {
      std::lock_guard guard (mutex);
      if (verb == "resolve") {
        const auto projection = p.value ("projection", std::string ("FULL"));
        if (projection != "LEAVES" && projection != "FULL") throw std::invalid_argument ("Unknown projection");
        r = client.resolve (p.at ("selection"), projection=="LEAVES", p.value ("limit", api::id (0)));
        ticket=QUuid::createUuid ().toString (QUuid::WithoutBraces).toStdString ();
        tickets.emplace (ticket,ticket_entry {r,clock::now ()});
      } else {
        ticket=p.at ("ticket").get<std::string> ();
        const auto it=tickets.find (ticket);
        if (it==tickets.end ()) throw std::invalid_argument ("Unknown or expired ticket; resolve again and pass the returned ticket string unchanged");
        it->second.last_used=clock::now ();
        const auto t=it->second.resolution.ticket;
        if (verb == "operate") {
          auto args = p.value ("parameters",json::object ());
          if (p.contains ("parameters_msgpack")) {
            if (p.contains ("parameters")) throw std::invalid_argument ("Choose one parameter encoding");
            args = json::from_msgpack (QByteArray::fromBase64 (
              QByteArray::fromStdString (p.at ("parameters_msgpack")), QByteArray::AbortOnBase64DecodingErrors).toStdString ());
          }
          r = client.operate (t,id (p.at ("handle")),p.at ("command"),std::move (args));
        } else if (verb == "lineage") r = client.lineage (t,id (p.at ("handle")));
        else if (verb == "ask") r = client.ask (t,p.contains ("operation") ? id (p.at ("operation")) : 0);
        else if (verb == "release") r = client.release (t,id (p.at ("operation")));
        else if (verb == "finish") r = client.finish (t);
        else if (verb == "cancel") r = client.cancel (t);
        else throw std::invalid_argument ("Unknown AUDMAP action");
      }
    }
    json out = {{"ticket",ticket}};
    if (r.operation) out["operation"] = std::to_string (r.operation);
    if (r.result.wait_for (std::chrono::milliseconds (timeout)) != std::future_status::ready)
      out["status"] = "PENDING";
    else {
      api::response result;
      try { result=r.result.get (); }
      catch (const api::protocol_error& error) {
        if (error.frame.size ()==3 && error.frame[0]==7) {
          std::lock_guard guard (mutex);
          tickets.erase (ticket);
        }
        throw;
      }
      out["status"] = result.status;
      if (p.value ("result_msgpack",false)) {
        const auto bytes = json::to_msgpack (result.data);
        out["data_msgpack"] = QByteArray (reinterpret_cast<const char*> (bytes.data ()),bytes.size ()).toBase64 ().toStdString ();
      } else out["data"] = result.data;
      if ((verb=="cancel" || verb=="finish") && result.status=="OK") {
        std::lock_guard guard (mutex);
        tickets.erase (ticket);
      }
    }
    return text (out.dump ());
  }
};

int run (QCoreApplication& app) {
  QCommandLineParser cli;
  cli.addHelpOption ();
  cli.addOption (QCommandLineOption ("save-tunnel-key","Read a replacement Tunnel key from stdin and store it in the system keyring"));
  for (const auto& opt: {"audmap-endpoint","identity","port","tunnel-id","tunnel-client"})
    cli.addOption (QCommandLineOption (opt,opt,"value"));
  cli.process (app);
  bool ok;
  int port = cli.isSet ("port") ? cli.value ("port").toInt (&ok) : 48727;
  if (port<=0 || port>65535) throw std::invalid_argument ("Invalid port");
  const QByteArray bearer = qgetenv ("ATHENA_MCP_TOKEN");
  if (bearer.size () < 32) throw std::invalid_argument ("Set ATHENA_MCP_TOKEN to a random secret of at least 32 bytes");
  api::options opts;
  opts.name = "ATHENA MCP";
  opts.endpoint = cli.value ("audmap-endpoint").toStdString ();
  if (!cli.isSet ("identity")) throw std::invalid_argument ("Specify --identity for this bridge");
  opts.identity = cli.value ("identity").toStdString ();
  bridge adapter (opts);
  mcp::server::configuration config;
  config.name="ATHENA AUDMAP"; config.host="127.0.0.1"; config.port=port; config.threadpool_size=4;
  mcp::server server (config);
  server.set_capabilities ({{"tools",json::object ()}});
  server.set_auth_handler ([auth="Bearer "+bearer.toStdString (),port] (const auto& credential,const auto& origin) {
    return credential==auth && (origin.empty () || origin=="http://127.0.0.1:"+std::to_string(port));
  });
  const json str={{"type","string"}}, integer={{"type","integer"}}, flag={{"type","boolean"}};
  json schema={{"type","object"},{"required",{"action"}},{"properties",{
    {"action",{{"enum",{"resolve","operate","ask","lineage","release","finish","cancel"}}}},
    {"ticket",str},{"operation",str},{"handle",str},{"selection",str},{"command",str},
    {"projection",{{"enum",{"FULL","LEAVES"}}}},{"limit",integer},{"wait_ms",integer},
    {"parameters",{{"type","object"}}},{"parameters_msgpack",str},{"result_msgpack",flag}}}};
  server.register_tool ({"athena_audmap_action","Resolve an AUDM selector, then pass the returned opaque ticket string unchanged in subsequent calls. Handles are ticket-local. PENDING is not a cancellation; ask for the retained result. Finish tickets when done.",schema,{}},
    [&] (const json& p,const std::string&) {return adapter.action (p);});
  QTimer expiry;
  QObject::connect (&expiry,&QTimer::timeout,&app,[&] {adapter.expire_idle ();});
  expiry.start (60000);
  server.register_tool ({"athena_audmap_permissions","Read the target ATHENA's effective connection grant. An unrestricted entry policy does not override resource command masks.",{{"type","object"}},{}},
    [&] (const json&,const std::string&) {
      return text (adapter.client.permissions ().is_null () ? "Target does not report its permissions" : adapter.client.permissions ().dump ());
    });
  server.register_tool ({"athena_audmap_help","Read the full versioned AUDM/AUDMAP manual. Page numbers start at 1.",{{"type","object"},{"properties",{{"page",integer}}}},{}},
    [] (const json& args,const std::string&) {
      const auto lines=(QString::fromUtf8 (audmap_bridge_guide)+"\n"+QString::fromUtf8 (audmap_manual)).split ('\n');
      const int page=args.value ("page",1), pages=(int(lines.size ())+79)/80;
      if (page<1 || page>pages) throw std::invalid_argument ("Page outside manual");
      return text ("Page "+std::to_string(page)+"/"+std::to_string(pages)+"\n"+lines.mid ((page-1)*80,80).join ('\n').toStdString ());
    });
  if (!server.start (false)) throw std::runtime_error ("Could not start loopback MCP server");
  QProcess tunnel;
  bool restartTunnel = false;
  if (cli.isSet ("tunnel-id")) {
    auto env=QProcessEnvironment::systemEnvironment ();
#ifdef __linux__
    if (cli.isSet ("save-tunnel-key") || env.value ("CONTROL_PLANE_API_KEY").isEmpty ()) {
      std::string replacement;
      if (cli.isSet ("save-tunnel-key") && (!std::getline (std::cin,replacement) || replacement.empty ()))
        throw std::invalid_argument ("Missing replacement runtime key on stdin");
      env.insert ("CONTROL_PLANE_API_KEY",QString::fromStdString (
        tunnel_secret (cli.value ("tunnel-id").toStdString (),replacement)));
    }
#endif
    if (env.value ("CONTROL_PLANE_API_KEY").isEmpty ()) throw std::runtime_error ("Missing Tunnel runtime API key");
    env.insert ("CONTROL_PLANE_TUNNEL_ID",cli.value ("tunnel-id"));
    env.insert ("MCP_SERVER_URL",QString ("http://127.0.0.1:%1/mcp").arg(port));
    // The supervised health listener is private to this bridge, not a shared service on :8080.
    if (!env.contains ("HEALTH_LISTEN_ADDR"))
      env.insert ("HEALTH_LISTEN_ADDR","127.0.0.1:0");
    env.insert ("ATHENA_MCP_AUTH","Bearer "+bearer);
    env.insert ("MCP_EXTRA_HEADERS","Authorization: env:ATHENA_MCP_AUTH");
    env.insert ("MCP_DISCOVERY_EXTRA_HEADERS","Authorization: env:ATHENA_MCP_AUTH");
    tunnel.setProcessEnvironment (env);
    tunnel.setProcessChannelMode (QProcess::MergedChannels);
#ifdef __linux__
    const auto parent=getpid ();
    tunnel.setChildProcessModifier ([parent] {
      if (prctl (PR_SET_PDEATHSIG,SIGKILL) || getppid ()!=parent) _exit(1);
    });
#endif
    auto program=QCoreApplication::applicationDirPath ()+"/tunnel-client-runtime";
#ifdef Q_OS_WIN
    program+=".exe";
#endif
    if (cli.isSet ("tunnel-client")) program=cli.value ("tunnel-client");
    tunnel.setProgram (program);
    tunnel.setArguments ({"run"});
    QObject::connect (&tunnel,&QProcess::readyRead,&tunnel,[&] {
      // QProcess retains incomplete lines across reads. Kill only once per child.
      while (tunnel.canReadLine ()) {
        const auto line=tunnel.readLine ();
        std::cerr << line.toStdString ();
        if (!stopping && !restartTunnel &&
            (line.contains ("WARN poll timed out") || line.contains ("WARN poll timeout"))) {
          restartTunnel=true;
          tunnel.kill ();
        }
      }
    });
    // Restart only after Qt has finished reaping the previous child. Keep
    // the bridge and its live AUDMAP tickets intact.
    QObject::connect (&tunnel,&QProcess::finished,&tunnel,[&](int code,QProcess::ExitStatus state){
      std::cerr << tunnel.readAll ().toStdString ();
      if (stopping) return;
      if (restartTunnel) {
        restartTunnel=false;
        std::cerr << "OpenAI Tunnel: restarting after poll timeout\n";
        tunnel.start ();
        if (!tunnel.waitForStarted ()) {
          std::cerr << tunnel.program ().toStdString () << ": " << tunnel.errorString ().toStdString () << '\n';
          app.exit (1);
        }
        return;
      }
      std::cerr << tunnel.program ().toStdString () << (state==QProcess::CrashExit?" crashed (":" exited (") << code << ")\n";
      app.exit(code ? code : 1);
    },Qt::QueuedConnection);
    tunnel.start ();
    if (!tunnel.waitForStarted ()) throw std::runtime_error ((program+": "+tunnel.errorString ()).toStdString ());
  }
  std::cerr<<"ATHENA MCP listening at http://127.0.0.1:"<<port<<"/mcp\n";
  std::signal (SIGTERM,stop_signal); std::signal (SIGINT,stop_signal);
  QTimer timer; QObject::connect (&timer,&QTimer::timeout,&app,[&]{if(stopping) app.quit();}); timer.start(200);
  const auto code=app.exec ();
  if (tunnel.state ()!=QProcess::NotRunning) { tunnel.kill (); tunnel.waitForFinished (); }
  server.stop ();
  return code;
}
}
int main(int argc,char** argv) {
  QCoreApplication app(argc,argv);
  try { return run(app); }
  catch (const std::exception& e) { std::cerr<<"athena-mcp: "<<e.what()<<'\n'; return 1; }
}
