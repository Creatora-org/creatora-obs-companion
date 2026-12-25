#include <QtCore/QCoreApplication>
#include <QtCore/QDebug>
#include <QtNetwork/QSslSocket>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 3) return 2;
    // Exclude the development Qt installation, which would mask a missing plugin.
    QCoreApplication::setLibraryPaths({QString::fromLocal8Bit(argv[1])});
    const bool ready = QSslSocket::supportsSsl();
    qInfo() << "Qt TLS backend:" << QSslSocket::activeBackend()
            << "available:" << QSslSocket::availableBackends();
    return ready && QSslSocket::activeBackend() == QString::fromLatin1(argv[2]) ? 0 : 1;
}
