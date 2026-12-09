// GPL-3.0-or-later.
#pragma once
#include <QJsonObject>
#include <QWidget>
#include <functional>
#include <memory>

class PlayerPresenter: public QObject {
  struct Impl;
  std::unique_ptr<Impl> d;
public:
  using Handler=std::function<void(const QString&,const QJsonObject&)>;
  PlayerPresenter(QWidget*,Handler);
  ~PlayerPresenter() override;
  QString start();
  void publish(const QJsonObject&,QByteArray current,QByteArray next);
};
