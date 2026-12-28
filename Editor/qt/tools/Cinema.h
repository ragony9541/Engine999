#pragma once
#include <QDialog>
#include <QImage>
#include <QStringList>
#include <atomic>

namespace cinema {
QImage titleCard(const QString& text);
void saveCard(const QImage& image,const QString& file);
int decode(const QString& file,const QString& output,int fps,const std::atomic_bool& cancel);
struct Job {
 QStringList args;
 QString folder;
 int first,last;
 int completed() const;
};
Job makeJob(QString project,QString shot,QString output,QString size,int fps,int samples,
            bool exr,bool passes,bool resume,int first,int last,QString lens,QString screen,QString frames);
void open(QWidget* parent,const QString& project);
}
