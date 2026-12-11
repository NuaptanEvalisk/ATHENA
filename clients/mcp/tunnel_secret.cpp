#include <libsecret/secret.h>
#include <stdexcept>
#include <string>

std::string tunnel_secret (const std::string& id, const std::string& replacement) {
  static const SecretSchema schema={"org.athena.McpTunnel",SECRET_SCHEMA_NONE,
    {{"tunnel",SECRET_SCHEMA_ATTRIBUTE_STRING},{nullptr,SECRET_SCHEMA_ATTRIBUTE_STRING}}};
  GError* error=nullptr;
  char* stored=nullptr;
  if (replacement.empty ())
    stored=secret_password_lookup_sync (&schema,nullptr,&error,"tunnel",id.c_str (),nullptr);
  else secret_password_store_sync (&schema,SECRET_COLLECTION_DEFAULT,"ATHENA MCP Tunnel",
    replacement.c_str (),nullptr,&error,"tunnel",id.c_str (),nullptr);
  if (error) {
    std::string message=error->message; g_error_free(error);
    throw std::runtime_error ("Tunnel credential store: "+message);
  }
  if (!replacement.empty ()) return replacement;
  if (!stored) throw std::runtime_error ("No runtime key stored for this tunnel");
  std::string result=stored; secret_password_free(stored); return result;
}
