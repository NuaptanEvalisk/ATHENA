#ifndef ATHENA_EXCEPTION_RECOVERY_HPP
#define ATHENA_EXCEPTION_RECOVERY_HPP

// A caller with a recovery boundary still wants diagnostics, but a throw is
// not yet evidence of a fatal application failure.
class tm_exception_recovery_scope {
public:
  tm_exception_recovery_scope ();
  ~tm_exception_recovery_scope ();
  tm_exception_recovery_scope (const tm_exception_recovery_scope&)= delete;
  tm_exception_recovery_scope& operator= (const tm_exception_recovery_scope&)= delete;
};

bool tm_exception_recovery_active ();

#endif
