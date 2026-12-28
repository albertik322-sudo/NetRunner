// This file is included only by the internal test build.
    QElapsedTimer rendering;
    if(strict&&args.contains("--pan-test")){
        QTimer::singleShot(400,window,[&](){
            bridge.benchmarkNetwork(1200);
            if(args.contains("--detail")){
                QTimer::singleShot(100,window,[&](){
                    auto board=window->findChild<QObject*>("board");if(!board)return;
                    board->setProperty("fitted",false);
                    board->setProperty("panX",-220.);board->setProperty("panY",-200.);
                    board->setProperty("zoom",.72);
                });
            }
            if(args.contains("--traffic")){
                auto probes=new QTimer(window);probes->setInterval(100);
                QObject::connect(probes,&QTimer::timeout,window,[&bridge](){bridge.probe(2,4);bridge.probe(17,19);});
                probes->start();
            }
            QTimer::singleShot(600,window,[&](){
                auto board=window->findChild<QObject*>("board");
                if(!board){qWarning()<<"No board";app.exit(9);return;}
                qInfo()<<"View"<<window->isExposed()<<window->isVisible()<<window->screen()->name()<<window->geometry()<<"zoom"<<board->property("zoom");
                auto elapsed=std::make_shared<QElapsedTimer>();elapsed->start();
                auto frames=std::make_shared<QVector<qint64>>();
                QObject::connect(window,&QQuickWindow::frameSwapped,window,[&,frames,elapsed,board](){
                    auto t=elapsed->elapsed();frames->append(t);
                    if(t>4000){
                        QVector<int> times;for(int j=1;j<frames->size();++j)times.push_back(frames->at(j)-frames->at(j-1));
                        std::sort(times.begin(),times.end());
                        qInfo()<<"pan frames"<<frames->size()<<"ms"<<t<<"fps"<<frames->size()*1000./t
                               <<"median ms"<<times.value(times.size()/2)<<"p95 ms"<<times.value(times.size()*95/100);
                        app.exit(0);return;
                    }
                    bool detail=args.contains("--detail");
                    board->setProperty("panX",double(detail?-500+520*std::sin(t/600.0):300+250*std::sin(t/600.0)));
                    board->setProperty("panY",double(detail?-330+340*std::cos(t/600.0):150+100*std::cos(t/600.0)));
                    window->update();
                },Qt::QueuedConnection);
                board->setProperty("panX",board->property("panX").toDouble()+1);
                window->update();
            });
        });
        QTimer::singleShot(15000,&app,[&](){app.exit(9);});
    }
    if(qaDisplay&&args.contains("--test-ui")){
        QTimer::singleShot(500,window,[&](){int result=runInteractions(window,&bridge);app.exit(result);});
    }
    int capture=args.indexOf("--capture");
    if(qaDisplay&&capture>0&&args.size()>capture+1){
        QString output=args[capture+1];QDir().mkpath(output);
        QStringList states=args.mid(capture+2);
        if(states.empty())states<<"main";
        auto timer=new QTimer(window);timer->setInterval(1400);
        rendering.start();
        QObject::connect(window,&QQuickWindow::frameSwapped,window,[&](){
            if(rendering.isValid()){qInfo()<<"first frame ms"<<rendering.elapsed();rendering.invalidate();}
        });
        QObject::connect(timer,&QTimer::timeout,window,[&,states,output,timer,n=-1,retries=0]()mutable{
            if((strict&&!samsung(window->screen()))||!(window->windowState()==Qt::WindowFullScreen?display->geometry():display->availableGeometry()).contains(window->geometry())){app.exit(5);return;}
            // Wait for the map of the final viewport, including after a large zoom.
            if(n>=0&&(states[n].startsWith("wave")||states[n].startsWith("room"))){
                auto board=window->property("board").value<QObject*>();
                if(board&&!board->property("radioReady").toBool()){
                    if(++retries>60){qWarning()<<"Coverage did not settle"<<states[n];app.exit(8);return;}
                    timer->setInterval(100);return;
                }
                retries=0;
            }
            if(n>=0 && !window->grabWindow().save(output+"/"+states[n]+".png")){app.exit(6);return;}
            if(++n==states.size()){app.quit();return;}
            if(states[n].size()>64||states[n].contains("/")||states[n].contains("\\")||states[n].contains(":")||states[n].contains("..")){app.exit(7);return;}
            // Capture the settled result even if frame production was
            // temporarily throttled on the non-activating review window.
            timer->setInterval(states[n].startsWith("success")?3000:1400);
            rendering.start();
            QMetaObject::invokeMethod(window,"review",Q_ARG(QVariant,states[n]));
            if(args.contains("--timing"))qInfo()<<"State"<<states[n]<<"update ms"<<rendering.elapsed();
        });
        timer->start();
    }
