#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "calibraciondialog.h"
#include <QDebug>
#include <QTimer>
#include <QTcpSocket>
#include <QFile>
#include <QTextStream>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QDir>
#include <QInputDialog>
#include <QLineEdit>
#include <QDesktopServices>
#include <QUrl>
#include <QMessageBox>
#include <QComboBox>
#include "xlsxdocument.h"
#include "xlsxformat.h"
#include <QColor>
#include <xlsxformat.h>
#include <xlsxworksheet.h>
#include "xlsxcellrange.h"
#include <xlsxchart.h>
#include <QFileInfo>
#include <xlsxabstractooxmlfile.h>
#include <QSize>
#include <QElapsedTimer>
#include <QtMath>
#include <QDataStream>
#include <QUdpSocket>
#include <algorithm>   // std::sort
#include <cmath>       // std::sqrt


const QString MainWindow::RUTA_CARPETA_CSV =
    "C:/Users/lucia/Universidad Rey Juan Carlos/"
    "Susana Borromeo López - TFG_Lucia_Interaccion/CSV";

bool isCapturing = false; // Variable para el estado de captura de datos
QSerialPort serial;

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , socket(new QTcpSocket(this)) //Iniciamos el socket
{
    ui->setupUi(this);

    connect(socket, &QTcpSocket::readyRead, this, &MainWindow::readData);

    //Para Generar la imagen de la interfaz
    QPixmap imagen(":/imagenes/foto.png");
    ui->label_12->setPixmap(imagen);
    ui->label_12->setScaledContents(true);

    timerAutoSD = new QTimer(this);
    connect(timerAutoSD, &QTimer::timeout, this, &MainWindow::solicitarActualizacionSD);
    timerAutoSD->start(5000); // Cada 5 segundos

    //Compruebo si “CSV” existe dentro de OneDrive; si no, la creo:
    QDir dir(RUTA_CARPETA_CSV);
    if (!dir.exists()) {
        bool ok = dir.mkpath(RUTA_CARPETA_CSV);
        if (!ok) {
            qWarning() << "No se pudo crear la carpeta CSV en OneDrive:" << RUTA_CARPETA_CSV;
        }
    }

    connect(ui->pushButton_listar, &QPushButton::clicked, this, &MainWindow::listarArchivosSD);
    connect(ui->pushButton_exportar, &QPushButton::clicked, this, &MainWindow::on_pushButton_exportar_clicked);

    //Propiedades básicas del comboArchivos:
    ui->comboArchivos->setEnabled(true);
    ui->comboArchivos->setEditable(false);
    ui->comboArchivos->setMinimumWidth(150);

    // Configuración inicial de los LEDs (apagados)
    ui->label_9->setStyleSheet("background-color: gray; border-radius: 10px; border: 1px solid black;"); //Led 1
    ui->label_10->setStyleSheet("background-color: gray; border-radius: 10px; border: 1px solid black;"); //Led 2
    ui->label_11->setStyleSheet("background-color: gray; border-radius: 10px; border: 1px solid black;"); //Led 3

    // Temporizador para el parpadeo del LED
    blinkTimer = new QTimer(this);
    connect(blinkTimer, &QTimer::timeout, this, &MainWindow::toggleLedGreen);
    ledState = false;

    // Apagar botón ON/OFF hasta tener conexión con la Raspberry
    ui->pushButton->setEnabled(false);

    // LED rojo encendido por defecto (estado de error/desconexión)
    ui->label_11->setStyleSheet("background-color: red; border-radius: 10px; border: 1px solid black;");

    //Nueva conexión IP automática
    udpSocket = new QUdpSocket(this);
    udpSocket->bind(45454, QUdpSocket::ShareAddress);
    connect(udpSocket, &QUdpSocket::readyRead, this, &MainWindow::procesarIPDesdeBroadcast);

    // Configurar las opciones en los QComboBox
    ui->comboGanancia->addItem("128", 128);
    ui->comboGanancia->addItem("64", 64);

    //ui->comboFrecuencia->addItem("20 ms", 20);
    ui->comboFrecuencia->addItem("50 ms", 50);
    ui->comboFrecuencia->addItem("70 ms", 70);
    ui->comboFrecuencia->addItem("90 ms", 90);
    ui->comboFrecuencia->addItem("100 ms", 100);

    // Conectar los cambios en la interfaz con las funciones
    connect(ui->comboGanancia, SIGNAL(currentIndexChanged(int)), this, SLOT(onGananciaChanged(int)));
    connect(ui->comboFrecuencia, SIGNAL(currentIndexChanged(int)), this, SLOT(onFrecuenciaChanged(int)));

    // Iniciar el puerto serie (ajusta el puerto según corresponda)
    serial.setPortName("COM5");  // Cambia según el puerto donde esté conectada la Pico
    serial.setBaudRate(QSerialPort::Baud115200);
    serial.open(QIODevice::WriteOnly);

}

MainWindow::~MainWindow()
{
    delete ui;
    serial.close();
}

void MainWindow::guardarMedidaEnCSV(int tiempo, double peso1, double peso2, double eps1, double eps2)
{
    QString nombreArchivo = RUTA_CARPETA_CSV + "/datos_recibidos.csv";

    const bool crearCabecera = !QFile::exists(nombreArchivo);
    QFile file(nombreArchivo);
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream out(&file);
        if (crearCabecera) {
            out << "Tiempo_ms,Peso1_g,Peso2_g,Eps1_ue,Eps2_ue\n";
        }
        out << tiempo << "," << peso1 << "," << peso2 << ","
            << eps1 << "," << eps2 << "\n";
        file.close();
    } else {
        qWarning() << "Error al abrir para escritura:" << nombreArchivo
                   << "->" << file.errorString();
    }
}

void MainWindow::on_pushButton_2_clicked() // Botón de captura de datos
{
    if (socket->state() == QAbstractSocket::ConnectedState) {
        static bool capturing = false;
        isCapturing = !isCapturing;

        if (isCapturing) {
            qDebug() << "Iniciando captura de datos...";
            socket->write("INICIAR\n");
            socket->flush();
            logMessage("Iniciando la captura de datos...");
            blinkTimer->start(500);  // Iniciar parpadeo del LED cada 500 ms
        } else {
            qDebug() << "Deteniendo captura de datos...";
            socket->write("DETENER\n");
            socket->flush();
            logMessage("Captura de datos detenida.");
            blinkTimer->stop();  // Detener parpadeo
            ui->label_9->setStyleSheet("background-color: green; border-radius: 10px; border: 1px solid black;"); // Mantener verde fijo
        }
    } else {
        logMessage("Error: No hay conexión con la Raspberry.");
    }
}

/***********************************************FUNCIÓN QUE RECIBE LOS DATOS DE LA RASPBERRY PI PICO W****************************************************/
void MainWindow::readData()
{
    QByteArray data = socket->readAll(); //Leemos todo lo que haya en el socket
    QStringList lineas = QString::fromUtf8(data).split("\n", Qt::SkipEmptyParts); //Separamos en líneas (cada "\n" produce un elemento en QStringList)

    // A continuación procesamos línea a línea:
    for (const QString& rawLine : lineas) {
        QString receivedData = rawLine.trimmed();
        qDebug() << "++++ Llegó this->readData(): rawBytes=" << rawLine << "    trimmed=" << receivedData;

        if (receivedData.isEmpty()) {
            continue;
        }

        /*******************************BLOQUE 1 ARCHIVOS**********************************/
        qDebug() << "Recibido:" << receivedData.toUtf8();

        if (receivedData.startsWith("ARCHIVOS:")) {
            qDebug() << "Entrando en bloque de listado de archivos";
            logMessage("Entrando en bloque de listado de archivos");

            // Extraer todo lo que viene después de “ARCHIVOS:”
            QString archivosStr = receivedData.mid(QString("ARCHIVOS:").length());
            qDebug() << "    archivosStr =" << archivosStr;

            // Separar por comas
            QStringList archivos = archivosStr.split(",", Qt::SkipEmptyParts);
            qDebug() << "    splitList contiene:" << archivos << "   (#=" << archivos.size() << ")";

            // Limpiar el QComboBox y volver a llenarlo
            ui->comboArchivos->clear(); // Limpiar lista actual
            ui->comboArchivos->addItems(archivos); // Añadir nuevos

            qDebug() << "    Después de addItems, comboArchivos tiene count() ="
                     << ui->comboArchivos->count();

            if (archivos.isEmpty()) {
                logMessage("No se encontraron archivos en la SD.");
            } else {
                logMessage(QString("Archivos disponibles: %1").arg(archivos.join(", ")));
            }
            continue;
        }

        /*******************************BLOQUE 2 CAPTURA INICIADA Y DETENIDA**********************************/
        // Mensajes de control
        if (receivedData == "CAPTURA_INICIADA") {
            logMessage("La Raspberry ha iniciado la captura de datos.");
            ui->label_9->setStyleSheet("background-color: green; border-radius: 10px; border: 1px solid black;");
            continue;
        }

        else if (receivedData == "CAPTURA_DETENIDA") {
            logMessage("La Raspberry ha detenido la captura de datos.");
            continue;
        }

        /*******************************BLOQUE 3 SD**********************************/
        // Mensaje de porcentaje de SD
        if (receivedData.startsWith("SD:")) {
            QString valor = receivedData.section(':', 1).trimmed();

            // Intentar convertir a número
            bool esNumero = false;
            int porcentaje = valor.toInt(&esNumero);

            if (esNumero) {
                updateSDProgressBar(porcentaje);

                if (solicitadoPorUsuario) {
                    logMessage(QString("Espacio disponible en la SD: %1%").arg(porcentaje));
                }
            } else {
                logMessage(QString("Archivo activo en SD: %1").arg(valor));
            }

            continue;
        }

        /*******************************BLOQUE 4 DESCARGA INICIADA**********************************/
        if (receivedData.startsWith("DESCARGA_INICIADA:")) {
            QString nombreArchivo = receivedData.mid(QString("DESCARGA_INICIADA:").length()).trimmed();
            archivoRecibiendo = nombreArchivo;

            QString rutaCompleta = RUTA_CARPETA_CSV + "/" + nombreArchivo;
            archivoDescarga.setFileName(rutaCompleta);
            ultimaRutaCsv = rutaCompleta;  // para exportar luego a Excel

            if (archivoDescarga.open(QIODevice::WriteOnly | QIODevice::Text)) {
                recibiendoArchivo = true;
                logMessage(QString("Descarga iniciada, guardando en '%1'").arg(rutaCompleta));
            } else {
                logMessage(QString("No pude abrir '%1' para descarga.").arg(rutaCompleta));
            }
            continue;
        }

        /*******************************BLOQUE 5 DESCARGA FINALIZADA**********************************/
        // Si estamos en modo recibiendoArchivo, todas las líneas intermedias las guardamos:
        if (recibiendoArchivo) {
            if (receivedData == "FIN_DESCARGA") {
                // Cuando llegue FIN_DESCARGA, cerramos el QFile y salimos de modo descarga.
                archivoDescarga.close();
                recibiendoArchivo = false;
                logMessage(
                    QString("Descarga finalizada: '%1'")
                        .arg(archivoRecibiendo)
                    );
                if (QFile::exists(archivoDescarga.fileName())) {
                    logMessage("Archivo guardado correctamente en OneDrive.");
                } else {
                    logMessage("ERROR: el archivo no se guardó correctamente en disco.");
                }
            } else {
                // Cada línea “X,Y,Z” la guardamos en el archivo
                QTextStream out(&archivoDescarga);
                out << receivedData << "\n";
            }
            continue;
        }

        /*******************************BLOQUE 6 DATOS SENSORES**********************************/
        // 🔹 Declarar porcentaje antes del bloque para evitar el error
        int porcentaje = -1;

        // Datos de sensores: tiempo, peso1, peso2
        if (receivedData.contains(",")) {
            QStringList valores = receivedData.split(",");
            if (valores.size() == 3 || valores.size() == 5) {
                int tiempo   = valores[0].toInt();
                double peso1 = valores[1].toDouble();
                double peso2 = valores[2].toDouble();

                double eps1 = std::numeric_limits<double>::quiet_NaN();
                double eps2 = std::numeric_limits<double>::quiet_NaN();
                if (valores.size() == 5) {
                    eps1 = valores[3].toDouble();
                    eps2 = valores[4].toDouble();
                }

                QString mensajeMedida = (valores.size() == 5)
                                            ? QString("Medida:\n - Tiempo: %1 ms\n - Peso 1: %2 g\n - Peso 2: %3 g\n - ε1: %4 µε\n - ε2: %5 µε")
                                                  .arg(tiempo)
                                                  .arg(peso1, 0,'f',4)
                                                  .arg(peso2, 0,'f',4)
                                                  .arg(eps1,  0,'f',2)
                                                  .arg(eps2,  0,'f',2)
                                            : QString("Medida:\n - Tiempo: %1 ms\n - Peso 1: %2 g\n - Peso 2: %3 g")
                                                  .arg(tiempo)
                                                  .arg(peso1, 0,'f',4)
                                                  .arg(peso2, 0,'f',4);

                logMessage(mensajeMedida);

                // Guarda a CSV local (si vienen ε, se guardan; si no, escribe NaN)
                guardarMedidaEnCSV(tiempo, peso1, peso2, eps1, eps2);
            }
            continue;
        }

        /*******************************BLOQUE 7 CONTENIDO**********************************/
        if (receivedData.startsWith("CONTENIDO:")) {
            QString contenido = receivedData.mid(QString("CONTENIDO:").length());

            // Guardar en el ordenador
            QFile file(archivoPendienteDescarga);
            if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                QTextStream out(&file);
                out << contenido;
                file.close();
                logMessage(QString("Descarga completada: %1").arg(archivoPendienteDescarga));
            } else {
                logMessage("Error al guardar el archivo descargado.");
            }

            continue;
        }

        /*******************************BLOQUE 7 RENOMBRAR, ELIMINAR Y ERROR**********************************/
        if (receivedData == "RENOMBRADO_OK") {
            logMessage("Archivo renombrado correctamente.");
            continue;
        }
        if (receivedData == "ELIMINADO_OK") {
            logMessage("🗑Archivo eliminado correctamente.");
            continue;
        }
        if (receivedData.startsWith("ERROR:")) {
            logMessage("Error recibido: " + receivedData.mid(6));
            continue;
        }

        // Si no entra en ninguno de los anteriores, lo mostramos como genérico
        logMessage("Datos recibidos: " + receivedData);

    }
}

//Dos funciones para listar archivos
void MainWindow::listarArchivosSD()
{
    qDebug() << "++Entró a listarArchivosSD(); voy a enviar: “LISTAR_ARCHIVOS”";
    if (socket->state() == QAbstractSocket::ConnectedState) {
        socket->write("LISTAR_ARCHIVOS\n");
        socket->flush();
        logMessage("Solicitando lista de archivos...");
    } else {
        logMessage("Error: No hay conexión con la Raspberry.");
    }
}

void MainWindow::on_pushButton_listar_clicked()
{
    listarArchivosSD();
}

void MainWindow::startCapture()
{
    isCapturing = true;
    ui->pushButton_2->setText("Detener captura");

    // Comando para iniciar la captura enviado a la Raspberry
    if (socket->state() == QAbstractSocket::ConnectedState) {
        socket->write("START_CAPTURE");
        socket->flush();
    }

    // Encender el LED verde y comenzar el parpadeo
    ledState = true;
    blinkTimer->start(500);  // Parpadeo cada 500 ms
}

void MainWindow::stopCapture()
{
    isCapturing = false;
    ui->pushButton_2->setText("Captura de datos");

    // Comando para detener la captura enviado a la Raspberry
    if (socket->state() == QAbstractSocket::ConnectedState) {
        socket->write("STOP_CAPTURE");
        socket->flush();
    }

    // Detener el parpadeo y apagar el LED verde
    blinkTimer->stop();
    ui->label_9->setStyleSheet("background-color: green; border-radius: 10px; border: 1px solid black;");
}

// Encendido/Apagado del sistema
void MainWindow::on_pushButton_clicked()
{
    static bool systemState = false;
    systemState = !systemState;

    if (systemState) {
        ui->pushButton->setText("Apagar Sistema");
        ui->label_9->setStyleSheet("background-color: green; border-radius: 10px; border: 1px solid black;");
        ui->label_11->setStyleSheet("background-color: gray; border-radius: 10px; border: 1px solid black;");
        logMessage("Sistema encendido.");
        logMessage("Sistema listo, presione captura de datos para comenzar.");

        // 🔹 Avisar a la Pico para poner LED verde fijo
        if (socket && socket->state() == QAbstractSocket::ConnectedState) {
            socket->write("ENCENDIDO\n");
            socket->flush();
        } else {
            logMessage("No hay conexión con la Raspberry (ENCENDIDO).");
        }

    } else {
        ui->pushButton->setText("Encender Sistema");
        ui->label_9->setStyleSheet("background-color: gray; border-radius: 10px; border: 1px solid black;");
        ui->label_11->setStyleSheet("background-color: red; border-radius: 10px; border: 1px solid black;");
        logMessage("Sistema apagado.");

        // 🔹 Avisar a la Pico para poner LED rojo
        if (socket && socket->state() == QAbstractSocket::ConnectedState) {
            socket->write("APAGADO\n");
            socket->flush();
        } else {
            logMessage("No hay conexión con la Raspberry (APAGADO).");
        }
    }
}

void MainWindow::toggleLedGreen()
{
    if (isCapturing) {
        if (ledState) {
            ui->label_9->setStyleSheet("background-color: black; border-radius: 10px; border: 1px solid black;");
        } else {
            ui->label_9->setStyleSheet("background-color: green; border-radius: 10px; border: 1px solid black;");
        }
        ledState = !ledState;
    }
}

void MainWindow::updateSDProgressBar(int porcentaje) //Barra SD
{
    ui->progressBar->setValue(porcentaje);  // Establece el valor de la barra
}

void MainWindow::onGananciaChanged(int index)
{
    gananciaSeleccionada = ui->comboGanancia->itemData(index).toInt();
    QString command = QString("GANANCIA:%1\n").arg(gananciaSeleccionada);

    // 🔹 Mostrar en consola
    logMessage(QString("Ganancia seleccionada: %1").arg(gananciaSeleccionada));

    // 🔹 Mostrar en GUI (label)
    ui->labelGananciaValor->setText(QString::number(gananciaSeleccionada));

    if (socket->state() == QAbstractSocket::ConnectedState) {
        socket->write(command.toUtf8());
        socket->flush();
    }
}

void MainWindow::onFrecuenciaChanged(int index)
{
    frecuenciaSeleccionada = ui->comboFrecuencia->itemData(index).toInt();
    QString command = QString("FRECUENCIA:%1\n").arg(frecuenciaSeleccionada);

    // 🔹 Mostrar en consola
    logMessage(QString("Frecuencia seleccionada: %1 ms").arg(frecuenciaSeleccionada));

    // 🔹 Mostrar en GUI (label)
    ui->labelFrecuenciaValor->setText(QString("%1 ms").arg(frecuenciaSeleccionada));

    if (socket->state() == QAbstractSocket::ConnectedState) {
        socket->write(command.toUtf8());
        socket->flush();
    }
}

void MainWindow::logMessage(const QString &message) {
    ui->textConsole->appendPlainText(message); // Agrega el mensaje a la consola
}

void MainWindow::on_btnCheckSD_clicked()
{
    if (socket->state() == QAbstractSocket::ConnectedState) {
        socket->write("CHECK_SD\n");
        socket->flush();
        solicitadoPorUsuario = true;
        logMessage("Solicitando espacio disponible en la SD...");

        // Espera 2 segundos antes de desactivar la variable
        QTimer::singleShot(2000, this, [this]() {
            solicitadoPorUsuario = false;
        });
    } else {
        logMessage("No hay conexión con la Raspberry.");
    }
}

//Dos funciones para descargar archivos
void MainWindow::descargarArchivoSeleccionado()
{
    if (isCapturing) {
        logMessage("No se puede descargar mientras capturando");
        return;
    }

    QString nombreArchivo = ui->comboArchivos->currentText();
    QString rutaDestino   = RUTA_CARPETA_CSV + "/" + nombreArchivo;
    archivoPendienteDescarga = rutaDestino;
    archivoDescarga.setFileName(archivoPendienteDescarga);
    archivoRecibiendo = nombreArchivo;


    // <-- Aquí guardas la ruta para luego exportar
    ultimaRutaCsv = rutaDestino;

    // pides la descarga a la Pico
    socket->write(QString("DESCARGAR:%1\n").arg(nombreArchivo).toUtf8());
    socket->flush();
    logMessage(QString("Solicitando descarga de '%1'…").arg(nombreArchivo));
}

void MainWindow::on_pushButton_descargar_clicked()
{
    descargarArchivoSeleccionado();
}

//Dos funciones para renombrar el archivo
void MainWindow::renombrarArchivoSeleccionado()
{
    QString archivoActual = ui->comboArchivos->currentText();
    if (archivoActual.isEmpty())
        return;

    bool ok;
    QString nuevoNombre = QInputDialog::getText(
        this,
        tr("Renombrar archivo"),
        tr("Nuevo nombre (con .csv):"),
        QLineEdit::Normal,
        archivoActual,
        &ok
        );
    if (!ok || nuevoNombre.isEmpty())
        return;

    // 1) Primero, envías el comando “RENOMBRAR:viejo.csv:nuevo.csv\n” a la Pico
    QString comando = QString("RENOMBRAR:%1:%2\n")
                          .arg(archivoActual)
                          .arg(nuevoNombre);
    socket->write(comando.toUtf8());
    socket->flush();
    logMessage(QString("Solicitando renombrado en la SD de la Pico: %1 → %2")
                   .arg(archivoActual, nuevoNombre));

    // 2) A continuación, renombramos la copia local que está en la carpeta OneDrive/CSV.
    //    Construimos las rutas absolutas viejo/nuevo dentro de RUTA_CARPETA_CSV:
    QString rutaVieja = RUTA_CARPETA_CSV + "/" + archivoActual;
    QString rutaNueva = RUTA_CARPETA_CSV + "/" + nuevoNombre;

    //    Solo intentamos renombrar si existe la copia en OneDrive:
    if (QFile::exists(rutaVieja)) {
        if (QFile::rename(rutaVieja, rutaNueva)) {
            logMessage(QString("Copia local renombrada: %1 → %2")
                           .arg(archivoActual, nuevoNombre));
        } else {
            //logMessage(QString("Falló renombrar local: %1").arg(rutaVieja));
        }
    } else {
        logMessage(QString("No existe para renombrar en OneDrive: %1").arg(rutaVieja));
    }

    // 3) Finalmente, refrescamos la lista de archivos en el combo después de un pequeño retardo,
    //    para asegurarnos de que la Pico haya devuelto el nuevo listado:
    QTimer::singleShot(500, this, [this]() {
        listarArchivosSD();
        logMessage("Lista de archivos actualizada tras el renombrado.");
    });
}

void MainWindow::on_pushButton_renombrar_clicked()
{
    renombrarArchivoSeleccionado();
}

//Dos funciones para abrir el archivo
void MainWindow::abrirArchivoSeleccionado()
{
    QString archivo = ui->comboArchivos->currentText();
    if (archivo.isEmpty()) {
        logMessage("No se ha seleccionado ningún archivo.");
        return;
    }

    QString rutaCompleta = RUTA_CARPETA_CSV + "/" + archivo;
    if (!QFile::exists(rutaCompleta)) {
        logMessage(QString("El archivo no existe en OneDrive (CSV): %1").arg(rutaCompleta));
        return;
    }

    // Abre el archivo con Excel (o la app asociada):
    QDesktopServices::openUrl(QUrl::fromLocalFile(rutaCompleta));
    logMessage(QString("Abriendo archivo desde OneDrive: %1").arg(rutaCompleta));
}

void MainWindow::on_pushButton_abrirdoc_clicked()
{
    abrirArchivoSeleccionado();
}

//Dos funciones para eliminar el archivo
void MainWindow::eliminarArchivoSeleccionado()
{
    QString archivo = ui->comboArchivos->currentText();
    if (archivo.isEmpty()) {
        logMessage("Selecciona un archivo para eliminar.");
        return;
    }

    QMessageBox::StandardButton confirmacion = QMessageBox::question(this, "Eliminar archivo",
                                                                     QString("¿Estás segura de que deseas eliminar '%1'?").arg(archivo),
                                                                     QMessageBox::Yes | QMessageBox::No);
    if (confirmacion == QMessageBox::Yes) {
        QString comando = QString("ELIMINAR:%1\n").arg(archivo);
        socket->write(comando.toUtf8());
        socket->flush();
        logMessage(QString("Solicitando eliminación de archivo: %1").arg(archivo));
    }

    QTimer::singleShot(1000, this, [this]() {
        listarArchivosSD();
        logMessage("Lista de archivos actualizada tras eliminación.");
    });
}

void MainWindow::on_pushButton_eliminar_clicked()
{
    eliminarArchivoSeleccionado();
}

void MainWindow::on_comboArchivos_currentIndexChanged(int index)
{
    QString texto = ui->comboArchivos->currentText();
    qDebug() << ">>> Slot on_comboArchivos_currentIndexChanged: índice=" << index
             << " texto=" << texto;

    // Aquí puedes reaccionar a la selección. Ejemplo:
    if (index < 0) {
        // Ningún elemento seleccionado
        return;
    }
    logMessage(QString("Se seleccionó '%1' en el comboArchivos").arg(texto));
}

void MainWindow::exportarDatosAExcel(const QString &rutaCsv)
{
    if (ultimaRutaCsv.isEmpty()) {
        logMessage("Primero debes descargar o seleccionar un CSV.");
        return;
    }
    generarExcelDesdeCsv(ultimaRutaCsv);
    if (!ultimaRutaExcel.isEmpty())
        abrirArchivo(ultimaRutaExcel);
}

void MainWindow::generarExcelDesdeCsv(const QString &rutaCsv)
{
    // 1) Leer CSV
    QFile f(rutaCsv);
    if (!f.open(QIODevice::ReadOnly|QIODevice::Text)) {
        logMessage(tr("No pude abrir CSV: %1").arg(rutaCsv));
        ultimaRutaExcel.clear();
        return;
    }
    QTextStream in(&f);
    QVector<QStringList> filas;
    while (!in.atEnd()) {
        QString line = in.readLine().trimmed();
        if (line.isEmpty()) continue;
        filas.append(line.split(',', Qt::SkipEmptyParts));
    }
    f.close();
    if (filas.isEmpty()) {
        logMessage("CSV vacío: nada que exportar.");
        ultimaRutaExcel.clear();
        return;
    }

    // 2) Crear XLSX
    QXlsx::Document doc;

    // 2a) Formato encabezado: negrita, fondo naranja claro, borde medio
    QXlsx::Format fmtH;
    fmtH.setFontBold(true);
    fmtH.setHorizontalAlignment(QXlsx::Format::AlignHCenter);
    fmtH.setPatternBackgroundColor(QColor(255,224,179));
    fmtH.setBorderStyle(QXlsx::Format::BorderMedium);
    fmtH.setBorderColor(QColor(0,0,0));

    // 2b) Formato datos: dos decimales, borde fino
    QXlsx::Format fmtD;
    fmtD.setNumberFormat("0.00");
    fmtD.setBorderStyle(QXlsx::Format::BorderThin);
    fmtD.setBorderColor(QColor(0,0,0));

    // 3) Volcar toda la tabla
    for (int i = 0; i < filas.size(); ++i) {
        for (int j = 0; j < filas[i].size(); ++j) {
            int row = i+1, col = j+1;
            const QString &cel = filas[i][j];
            if (i == 0) {
                doc.write(row, col, cel, fmtH);
            } else {
                bool ok = false;
                double v = cel.toDouble(&ok);
                if (ok) doc.write(row, col, v, fmtD);
                else    doc.write(row, col, cel, fmtD);
            }
        }
    }

    // 4) Ajustar anchos de columnas dinámicamente
    const int numCols = filas[0].size();
    for (int c = 1; c <= numCols; ++c) {
        // heurística de ancho: primera más ancha (tiempo), el resto medio
        int ancho = (c == 1) ? 15 : 14;
        doc.setColumnWidth(c, c, ancho);

        // 5) ÚNICA GRÁFICA: Deformación (µε) vs Tiempo
        QXlsx::Worksheet *ws = doc.currentWorksheet();
        if (!ws) return;

        // Localiza columnas por cabecera
        const QStringList headers = filas[0];
        auto findCol = [&](const QString &name)->int {
            for (int i = 0; i < headers.size(); ++i)
                if (headers[i].trimmed().compare(name, Qt::CaseInsensitive) == 0)
                    return i + 1; // 1-based
            return -1;
        };
        int cTiempo = findCol("Tiempo_ms");
        int cEps1   = findCol("Eps1_ue");
        int cEps2   = findCol("Eps2_ue");

        // Si no hay columnas de deformación, informamos y continuamos sin gráfico
        if (cTiempo <= 0 || (cEps1 <= 0 && cEps2 <= 0)) {
            logMessage("No se encontraron columnas de deformación (Eps1_ue/Eps2_ue) para graficar.");
        } else {
            // Insertar gráfico en E5 (fila 5, col 5)
            const QSize chartSize(640, 480);
            auto chart = doc.insertChart(5, 5, chartSize);
            chart->setChartType(QXlsx::Chart::CT_LineChart);

            // Series de ε (si existen). Usamos rango Y; el eje X será el índice, pero
            // etiquetamos como Tiempo (ms) en el título del eje.
            if (cEps1 > 0)
                chart->addSeries(QXlsx::CellRange(2, cEps1, filas.size(), cEps1), ws);
            if (cEps2 > 0)
                chart->addSeries(QXlsx::CellRange(2, cEps2, filas.size(), cEps2), ws);

            chart->setChartTitle(QStringLiteral("Deformación (µε) en función del tiempo"));
            chart->setAxisTitle(QXlsx::Chart::Bottom, QStringLiteral(""));
            chart->setAxisTitle(QXlsx::Chart::Left,   QStringLiteral("Deformación (µε)"));
            chart->setChartLegend(QXlsx::Chart::Right);
        }

        // 6) Guardar el documento XLSX junto al CSV en OneDrive
        QFileInfo inf(rutaCsv);
        QString destino = QDir("C:/Users/lucia/Universidad Rey Juan Carlos/Susana Borromeo López - TFG_Lucia_Interaccion/CSV")
                              .absoluteFilePath(inf.completeBaseName() + ".xlsx");

        if (doc.saveAs(destino)) {
            logMessage(tr("Archivo Excel creado en la nube: %1").arg(destino));
            ultimaRutaExcel = destino;
        } else {
            logMessage("Error al guardar el archivo XLSX en la nube.");
            ultimaRutaExcel.clear();
        }
    }
}

void MainWindow::abrirArchivo(const QString &ruta)
{
    if (QFile::exists(ruta))
        QDesktopServices::openUrl(QUrl::fromLocalFile(ruta));
    else
        logMessage(tr("No existe el archivo: %1").arg(ruta));
}

void MainWindow::on_pushButton_exportar_clicked()
{
    if (ultimaRutaCsv.isEmpty()) {
        logMessage("Primero debes descargar o seleccionar un CSV.");
        return;
    }

    exportarDatosAExcel(ultimaRutaCsv);
    //generarExcelDesdeCsv(ultimaRutaCsv);

    if (!ultimaRutaExcel.isEmpty()) {
        abrirArchivo(ultimaRutaExcel);
    }
}

void MainWindow::procesarIPDesdeBroadcast() {
    while (udpSocket->hasPendingDatagrams()) {
        QByteArray datagrama;
        datagrama.resize(udpSocket->pendingDatagramSize());
        udpSocket->readDatagram(datagrama.data(), datagrama.size());

        QString mensaje(datagrama);
        if (mensaje.startsWith("IP:")) {
            QString ipDetectada = mensaje.section(':', 1).trimmed();
            logMessage("Raspberry detectada en IP: " + ipDetectada);
            qDebug() << "IP recibida de Raspberry:" << ipDetectada;

            // Intentar conectar
            socket->abort();  // Cancelar conexiones previas
            socket->connectToHost(ipDetectada, 50505);

            if (socket->waitForConnected(5000)) {
                conexionEstablecida = true;
                logMessage("Conectado automáticamente a la Raspberry en " + ipDetectada);
                qDebug() << "Conexión establecida con Raspberry.";

                // Asociar lectura del socket
                connect(socket, &QTcpSocket::readyRead, this, &MainWindow::readData);

                // Activar el botón ON/OFF
                ui->pushButton->setEnabled(true);

                // Mensaje de bienvenida
                logMessage("Sistema conectado. Para inicializar, presione el botón ON/OFF.");

            } else {
                logMessage("No se pudo conectar automáticamente a " + ipDetectada);
                qDebug() << "Fallo en la conexión TCP a:" << ipDetectada;
            }
        }
    }
}

void MainWindow::solicitarActualizacionSD()
{
    if (socket->state() == QAbstractSocket::ConnectedState) {
        solicitadoPorUsuario = false;  // Es automático, no mostrar en consola
        socket->write("CHECK_SD\n");
        socket->flush();
    }
}
