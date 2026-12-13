#include "MainWindow.h"
#include <QApplication>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QAction>
#include <QTimer>
#include <iostream>
int main(int argc,char **argv){QApplication app(argc,argv);MainWindow w;w.show();int result=0;
QTimer::singleShot(500,[&]{auto *tray=w.findChild<QSystemTrayIcon*>();
if(!tray || !tray->isVisible()){std::cerr<<"Tray unavailable";app.exit(2);return;}
w.close();if(w.isVisible())result=1;
tray->contextMenu()->actions().first()->trigger();if(!w.isVisible())result=1;
std::cout<<(result?"FAIL":"PASS")<<" tray visible, close hides, menu restores"<<std::endl;
tray->contextMenu()->actions().last()->trigger();});
QTimer::singleShot(5000,[&]{app.exit(3);});int code=app.exec();return code?code:result;}
