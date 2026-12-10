// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#pragma once
#include <QCoreApplication>
#include <QProcess>
#include <QStandardPaths>

inline QString presenterIdentityDir() {
  return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/ATHENA/presenter-tls";
}
inline QString presenterRootCertificate() { return presenterIdentityDir()+"/ATHENA-Presenter-CA.cer"; }
inline void startPresenterTls(QProcess& process, QString mode, QStringList extra = {}) {
  auto exe=QCoreApplication::applicationDirPath()+"/athena-presenter-tls";
#ifdef Q_OS_WIN
  exe+=".exe";
#endif
  QStringList args={mode,presenterIdentityDir()};
  process.start(exe,args+extra);
}
