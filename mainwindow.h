#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QTcpSocket>
#include <QTimer>
#include <QFile>
#include <QPlainTextEdit>
#include <QUdpSocket>
#include <QElapsedTimer>
#include <QSet>
#include <QVector>
#include "calibraciondialog.h"

class CalibracionDialog;

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    void on_pushButton_2_clicked(); // Captura de datos (iniciar/detener)
    void on_pushButton_clicked(); // ON/OFF sistema
    void toggleLedGreen(); // Parpadeo del LED verde
    void updateSDProgressBar(int porcentaje); //Barra progreso SD
    void onGananciaChanged(int index);
    void onFrecuenciaChanged(int index);
    void logMessage(const QString &message);
    void readData();  // Declaración de la función para leer datos desde socket
    void on_btnCheckSD_clicked(); //Consultar espacio SD

    //Gestión de archivos
    void listarArchivosSD();
    void on_pushButton_listar_clicked();
    void descargarArchivoSeleccionado();
    void on_pushButton_descargar_clicked();
    void renombrarArchivoSeleccionado();
    void on_pushButton_renombrar_clicked();
    void abrirArchivoSeleccionado();
    void on_pushButton_abrirdoc_clicked();
    void eliminarArchivoSeleccionado();
    void on_pushButton_eliminar_clicked();
    void on_comboArchivos_currentIndexChanged(int index);
    void guardarMedidaEnCSV(int tiempo, double peso1, double peso2, double eps1, double eps2);
    void exportarDatosAExcel(const QString &rutaCsv);
    void abrirArchivo(const QString &ruta);
    void on_pushButton_exportar_clicked();
    void procesarIPDesdeBroadcast();
    void solicitarActualizacionSD();

private:
    Ui::MainWindow *ui;
    QTcpSocket *socket;  //Objeto para conexión con Raspberry Pi Pico
    QTimer *blinkTimer;
    QTimer *timerAutoSD;
    static const QString RUTA_CARPETA_CSV;
    QUdpSocket *udpSocket;
    CalibracionDialog *dlgCal_ = nullptr;

    bool ledState;
    bool solicitadoPorUsuario = false; // Indica si el usuario ha pedido ver la SD
    bool conexionEstablecida = false;

    int gananciaSeleccionada;
    int frecuenciaSeleccionada;

    // Variables para gestión de archivos
    bool recibiendoArchivo = false;
    QFile archivoDescarga;
    QString archivoPendienteDescarga;
    QString archivoRecibiendo;
    QString ultimaRutaExcel;
    QString ultimaRutaCsv;
    QString rutaLocalDelCsv;

    void startCapture(); // Iniciar captura
    void stopCapture();  // Detener captura
    void generarExcelDesdeCsv(const QString &rutaCsv);

};

#endif // MAINWINDOW_H
