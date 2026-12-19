/*
 *    Copyright (C) 2018
 *    Matthias P. Braendli (matthias.braendli@mpb.li)
 *
 *    Copyright (C) 2017
 *    Albrecht Lohofener (albrechtloh@gmx.de)
 *
 *    This file is based on SDR-J
 *    Copyright (C) 2010, 2011, 2012
 *    Jan van Katwijk (J.vanKatwijk@gmail.com)
 *
 *    The I/Q recording was reworked and the gain of the AGC (deviceGain)
 *    added with the help of an AI assistant (Claude Code).
 *
 *    This file is part of the welle.io.
 *    Many of the ideas as implemented in welle.io are derived from
 *    other work, made available through the GNU general Public License.
 *    All copyrights of the original authors are recognized.
 *
 *    welle.io is free software; you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation; either version 2 of the License, or
 *    (at your option) any later version.
 *
 *    welle.io is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with welle.io; if not, write to the Free Software
 *    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QThread>
#include <QUrl>
#include <QTimeZone>
#include <stdexcept>

#include "radio_controller.h"
#ifdef HAVE_SOAPYSDR
#include "soapy_sdr.h"
#endif /* HAVE_SOAPYSDR */
#include "input_factory.h"
#include "raw_file.h"
#include "rtl_tcp.h"
#ifdef HAVE_V4L2_SDR
#include "v4l2_sdr.h"
#endif

#define AUDIOBUFFERSIZE 32768

static QString serialise_serviceid(quint32 serviceid) {
    return QString::asprintf("%x", serviceid);
}

static quint32 deserialise_serviceid(const char *input)
{
    long value = 0;
    errno = 0;

    char* endptr = nullptr;
    value = strtol(input, &endptr, 16);

    if ((value == LONG_MIN or value == LONG_MAX) and errno == ERANGE) {
        return 0;
    }
    else if (value == 0 and errno != 0) {
        return 0;
    }
    else if (input == endptr) {
        return 0;
    }
    else if (*endptr != '\0') {
        return 0;
    }

    return value;
}

CRadioController::CRadioController(QVariantMap& commandLineOptions, QObject *parent)
    : QObject(parent)
    , commandLineOptions(commandLineOptions)
    , audioBuffer(2 * AUDIOBUFFERSIZE)
    , audio(audioBuffer)
{
    // Init the technical data
    resetTechnicalData();

    // Init timers
    connect(&labelTimer, &QTimer::timeout, this, &CRadioController::labelTimerTimeout);
    connect(&stationTimer, &QTimer::timeout, this, &CRadioController::stationTimerTimeout);
    connect(&channelTimer, &QTimer::timeout, this, &CRadioController::channelTimerTimeout);

    // Look for SPI services (station logos) in the received ensemble
    connect(&spiTimer, &QTimer::timeout, this, &CRadioController::spiTimerTimeout);
    spiTimer.start(3000);

    // FIG 0/17 (programme type, language) can arrive after the service has
    // started, and it can change while the service plays (#968)
    connect(&serviceInfoTimer, &QTimer::timeout, this, &CRadioController::updateServiceInfo);
    serviceInfoTimer.start(1000);

    // The AGC of the device changes the gain without telling it
    connect(&gainTimer, &QTimer::timeout, this, &CRadioController::gainTimerTimeout);
    gainTimer.start(500);

    // Count the services with a logo (the signal comes from the decoder thread)
    connect(this, &CRadioController::serviceLogoReceived, this, [this](quint32 sId, QByteArray) {
        spiLogoServices.insert(sId);
        if (spiLogoCount != spiLogoServices.size()) {
            spiLogoCount = spiLogoServices.size();
            emit spiLogoCountChanged();
        }
    });

    // Use the signal slot mechanism is necessary because the backend runs in a different thread
    connect(this, &CRadioController::switchToNextChannel,
            this, &CRadioController::nextChannel);

    connect(this, &CRadioController::ensembleIdUpdated,
            this, &CRadioController::ensembleId);

    qRegisterMetaType<DabLabel>("DabLabel&");
    connect(this, &CRadioController::ensembleLabelUpdated,
            this, &CRadioController::ensembleLabel);
        
    connect(this, &CRadioController::serviceDetected,
            this, &CRadioController::serviceId);

    qRegisterMetaType<dab_date_time_t>("dab_date_time_t");
    connect(this, &CRadioController::dateTimeUpdated,
            this, &CRadioController::displayDateTime);

    connect(this, &CRadioController::restartServiceRequested,
            this, &CRadioController::restartService);

    connect(&recordTimer, &QTimer::timeout, this, &CRadioController::recordTimerTimeout);
}

CRadioController::~CRadioController()
{
    closeDevice();
    qDebug() << "RadioController:" << "Deleting CRadioController";
}

void CRadioController::closeDevice()
{
    qDebug() << "RadioController:" << "Close device";

    finishRecording(tr("The recording was stopped because the input device was closed."));
    radioReceiver.reset();
    device.reset();
    audio.reset();
    setInputRunning(false);

    // Reset the technical data
    resetTechnicalData();

    emit deviceClosed();
    emit recorderChanged();
}

CDeviceID CRadioController::openDevice(CDeviceID deviceId, bool force, QVariant param1, QVariant param2)
{
    if(this->deviceId != deviceId || force) {
        closeDevice();
        device.reset(CInputFactory::GetDevice(*this, deviceId));

        // Set rtl_tcp settings
        if (device->getID() == CDeviceID::RTL_TCP) {
            CRTL_TCP_Client* RTL_TCP_Client = static_cast<CRTL_TCP_Client*>(device.get());

            RTL_TCP_Client->setServerAddress(param1.toString().toStdString());
            RTL_TCP_Client->setPort(param2.toInt());
        }

#ifdef HAVE_V4L2_SDR
        // The chosen Linux kernel SDR device, otherwise the first one
        if (device->getID() == CDeviceID::V4L2 && !param1.toString().isEmpty()) {
            CV4L2Sdr* v4l2 = static_cast<CV4L2Sdr*>(device.get());
            if (!v4l2->selectDevice(param1.toString().toStdString())) {
                setErrorMessage(tr("Error while opening device ") + param1.toString());
                device.reset(CInputFactory::GetDevice(*this, CDeviceID::NULLDEVICE));
            }
        }
#endif

        // Set rtl_tcp settings
        if (device->getID() == CDeviceID::RAWFILE) {
            CRAWFile* rawFile = static_cast<CRAWFile*>(device.get());
#ifdef __ANDROID__
            // Using QFile is necessary to get access to com.android.externalstorage.ExternalStorageProvider
            rawFileAndroid.reset(new QFile(param1.toString()));
            bool ret = rawFileAndroid->open(QIODevice::ReadOnly);
            if(!ret) {
                setErrorMessage(tr("Error while opening file ") + param1.toString());
            }
            else {
                rawFile->setFileHandle(rawFileAndroid->handle(), param2.toString().toStdString());
            }
#else
            rawFile->setFileName(param1.toString().toStdString(), param2.toString().toStdString());
#endif
        }

        initialise();
    }

    emit recorderChanged();
    return device->getID();
}

CDeviceID CRadioController::openDevice()
{
    closeDevice();
    device.reset(CInputFactory::GetDevice(*this, "auto"));
    initialise();

    emit recorderChanged();
    return device->getID();
}

void CRadioController::setDeviceParam(QString param, int value)
{
    DeviceParam dp;
    if (param == "biastee") {
        dp = DeviceParam::BiasTee;
    }
    else if (param == "airspygainmode") {
        dp = DeviceParam::AirspyGainMode;
    }
    else {
        qDebug() << "Invalid device parameter setting: " << param;
        return;
    }

    deviceParametersInt[dp] = value;

    if (device && device->setDeviceParam(dp, value) && dp == DeviceParam::AirspyGainMode) {
        // The gain mode changes the gain range and the gain
        if (gainCount != device->getGainCount()) {
            gainCount = device->getGainCount();
            emit gainCountChanged(gainCount);
        }
        if (!isAGC) {
            currentManualGainValue = device->setGain(currentManualGain);
            emit gainValueChanged(currentManualGainValue);
        }
    }
}

void CRadioController::setDeviceParam(QString param, QString value)
{
    DeviceParam dp;
    bool deviceParamChanged = false;

    if (param == "SoapySDRAntenna") {
        dp = DeviceParam::SoapySDRAntenna;
    }
    else if (param == "SoapySDRDriverArgs") {
        dp = DeviceParam::SoapySDRDriverArgs;
    }
    else if (param == "SoapySDRClockSource") {
        dp = DeviceParam::SoapySDRClockSource;
    }
    else {
        qDebug() << "Invalid device parameter setting: " << param;
        return;
    }

    std::string v = value.toStdString();

    if (deviceParametersString[dp] != v) {
        deviceParamChanged = true;
        deviceParametersString[dp] = v;
    }

    if (device && deviceParamChanged) {
        device->setDeviceParam(dp, v);
        if (dp == DeviceParam::SoapySDRDriverArgs)
            openDevice(CDeviceID::SOAPYSDR,1);
    }
}

void CRadioController::play(QString channel, QString title, quint32 service)
{
    if (channel == "") {
        return;
    }

    currentTitle = title;
    emit titleChanged();


    qDebug() << "RadioController:" << "Play:" << title << serialise_serviceid(service) << "on channel" << channel;

    if (isChannelScan == true) {
        stopScan();
    }

    bool isRestartOk = deviceRestart();
    // Same service in another ensemble: setChannel() creates a new receiver,
    // which has to be told to decode the service again
    const bool isNewChannel = currentChannel != channel;
    setChannel(channel, false);
    setService(service, isNewChannel);

    currentLastChannel = QStringList() << serialise_serviceid(service) << channel;
    QSettings settings;
    settings.setValue("lastchannel", currentLastChannel);

    if (isRestartOk) {
        isPlaying = true;
        emit isPlayingChanged(isPlaying);
    } else {
        resetTechnicalData();
        currentTitle = title;
        emit titleChanged();
        currentText = tr("Playback failed");
        emit textChanged();
    }
}

void CRadioController::stop()
{
    finishRecording(tr("The recording was stopped because the playback stopped."));

    if (radioReceiver) {
        radioReceiver->stop();
    }

    if (device) {
        device->stop();
        setInputRunning(false);
    }
    else
        throw std::runtime_error("device is null in file " + std::string(__FILE__) +":"+ std::to_string(__LINE__));

    QString title = currentTitle;
    resetTechnicalData();
    currentTitle = title;
    emit titleChanged();
    currentText = tr("Stopped");
    emit textChanged();

    audio.stop();
    labelTimer.stop();
}

void CRadioController::setService(uint32_t service, bool force)
{
    if (currentService != service or force or isPlaying == false) {
        // Stop the previous service now. Otherwise it is decoded until the
        // new one starts and its slides appear after the reset (#912).
        if (radioReceiver) {
            for (const auto& s : radioReceiver->getServiceList()) {
                if (s.serviceId == currentService)
                    radioReceiver->removeServiceToDecode(s);
            }
        }

        currentService = service;
        autoService = service;
        emit stationChanged();
        emit autoServiceChanged(autoService);

        // Clear old data
        currentStationType = "";
        emit stationTypChanged();

        currentLanguageType = "";
        emit languageTypeChanged();

        currentText = "";
        emit textChanged();

        audioMode = "";
        emit audioModeChanged(audioMode);

        resetPad();

        // Start at once if the service is already known (same ensemble),
        // otherwise wait until it was found inside the signal
        stationTimer.start(1000);
        stationTimerTimeout();
    }
}

void CRadioController::setAutoPlay(bool isAutoPlayValue, QString channel, QString service)
{
    isAutoPlay = isAutoPlayValue;
    autoChannel = channel;
    emit autoChannelChanged(autoChannel);
    autoService = deserialise_serviceid(service.toStdString().c_str());
    emit autoServiceChanged(autoService);
    currentLastChannel = QStringList() << service << channel;
}

void CRadioController::setVolume(qreal Volume)
{
    currentVolume = Volume;
    audio.setVolume(Volume);
    emit volumeChanged(currentVolume);
}

void CRadioController::setChannel(QString Channel, bool isScan, bool Force)
{
    if (currentChannel != Channel || Force == true || isPlaying == false) {
        if (device && device->getID() == CDeviceID::RAWFILE) {
            currentChannel = "File";
            if (!isScan)
                autoChannel = currentChannel;
            currentEId = 0;
            currentEnsembleLabel = "";
            currentFrequency = 0;
        }
        else { // A real device
            if(radioReceiver)
                radioReceiver->stop(); // Stop the demodulator in order to avoid working with old data
            currentChannel = Channel;
            if (!isScan)
                autoChannel = currentChannel;
            currentEId = 0;
            currentEnsembleLabel = "";

            // Convert channel into a frequency
            const int frequency = channels.getFrequency(Channel.toStdString());
            // A recording holds one channel
            if (frequency != currentFrequency)
                finishRecording(tr("The recording was stopped because the channel changed."));
            currentFrequency = frequency;

            if(currentFrequency != 0 && device) {
                qDebug() << "RadioController: Tune to channel" <<  Channel << "->" << currentFrequency/1e6 << "MHz";
                device->setFrequency(currentFrequency);
                device->reset(); // Clear buffer
            }
        }

        // Restart demodulator and decoder
        if(device) {
            radioReceiver = std::make_unique<RadioReceiver>(*this, *device, rro, 1);
            radioReceiver->setReceiverOptions(rro);
            radioReceiver->restart(isScan);
            resetSpiState();
        }

        emit channelChanged();
        if (!isScan)
            emit autoChannelChanged(autoChannel);
        emit ensembleChanged();
        emit ensembleIdChanged();
        emit frequencyChanged();
    }
}

void CRadioController::setManualChannel(QString Channel)
{
    // Otherwise tune to channel and play first found station
    qDebug() << "RadioController: Tune to channel" <<  Channel;

    deviceRestart();

    currentTitle = Channel;
    emit titleChanged();

    currentService = 0;
    emit stationChanged();

    currentStationType = "";
    emit stationTypChanged();

    currentLanguageType = "";
    emit languageTypeChanged();

    currentText = "";
    emit textChanged();

    resetPad();

    // Switch channel
    setChannel(Channel, false, true);
}

void CRadioController::startScan(void)
{
    qDebug() << "RadioController:" << "Start channel scan";

    if (!device)
        return;

    stop();

    // Without a working receiver (Null device, rtl_tcp server not reachable)
    // no channel would ever report a signal and the scan would hang at the
    // first channel
    if (!deviceRestart()) {
        currentTitle = tr("No receiver");
        emit titleChanged();
        currentText = "";
        emit textChanged();
        emit scanStopped();
        return;
    }

    if(device && device->getID() == CDeviceID::RAWFILE) {
        currentTitle = tr("RAW File");
        const auto FirstChannel = QString::fromStdString(Channels::firstChannel);
        setChannel(FirstChannel, false); // Just a dummy
        emit scanStopped();
    }
    else
    {
        // Start with lowest frequency
        QString Channel = QString::fromStdString(Channels::firstChannel);
        setChannel(Channel, true);

        isChannelScan = true;
        emit isChannelScanChanged(isChannelScan);
        stationCount = 0;
        currentTitle = tr("Scanning") + " ... " + Channel
                + " (" + QString::number((1 * 100 / NUMBEROFCHANNELS)) + "%)";
        emit titleChanged();

        currentText = tr("Found channels") + ": " + QString::number(stationCount);
        emit textChanged();

        currentService = 0;
        emit stationChanged();

        currentStationType = "";
        emit stationTypChanged();

        currentLanguageType = "";
        emit languageTypeChanged();

        emit scanProgress(0);
    }
}

void CRadioController::stopScan(void)
{
    qDebug() << "RadioController:" << "Stop channel scan";

    currentTitle = tr("No Station");
    emit titleChanged();

    currentText = "";
    emit textChanged();

    isChannelScan = false;
    emit isChannelScanChanged(isChannelScan);
    emit scanStopped();

    stop();
}

void CRadioController::setAGC(bool isAGC)
{
    this->isAGC = isAGC;

    if (device) {
        device->setAgc(isAGC);

        if (!isAGC) {
            device->setGain(currentManualGain);
            qDebug() << "RadioController:" << "AGC off";
        }
        else {
            qDebug() << "RadioController:" <<  "AGC on";
        }
    }

    emit agcChanged(isAGC);
}

void CRadioController::disableCoarseCorrector(bool disable)
{
    rro.disableCoarseCorrector = disable;
    if (radioReceiver) {
        radioReceiver->setReceiverOptions(rro);
    }
}

void CRadioController::enableTIIDecode(bool enable)
{
    rro.decodeTII = enable;
    if (radioReceiver) {
        radioReceiver->setReceiverOptions(rro);
    }
}

void CRadioController::selectFFTWindowPlacement(int fft_window_placement_ix)
{
    if (fft_window_placement_ix == 0) {
        rro.fftPlacementMethod = FFTPlacementMethod::StrongestPeak;
    }
    else if (fft_window_placement_ix == 1) {
        rro.fftPlacementMethod = FFTPlacementMethod::EarliestPeakWithBinning;
    }
    else if (fft_window_placement_ix == 2) {
        rro.fftPlacementMethod = FFTPlacementMethod::ThresholdBeforePeak;
    }
    else {
        std::clog << "Invalid FFT window placement " <<
            fft_window_placement_ix << " chosen" << std::endl;
        return;
    }

    if (radioReceiver) {
        radioReceiver->setReceiverOptions(rro);
    }
}

void CRadioController::setFreqSyncMethod(int fsm_ix)
{
    rro.freqsyncMethod = static_cast<FreqsyncMethod>(fsm_ix);

    if (radioReceiver) {
        radioReceiver->setReceiverOptions(rro);
    }
}

void CRadioController::setDemodulationMethod(int method)
{
    const auto m = method == 1 ? DemodulationMethod::Coherent : DemodulationMethod::Differential;
    if (m == rro.demodulationMethod)
        return;
    rro.demodulationMethod = m;

    if (radioReceiver) {
        radioReceiver->setReceiverOptions(rro);
    }
    emit demodulationMethodChanged(static_cast<int>(m));
}

void CRadioController::setGain(int Gain)
{
    currentManualGain = Gain;
    emit gainChanged(currentManualGain);

    if (device) {
        currentManualGainValue = device->setGain(Gain);
        emit gainValueChanged(currentManualGainValue);

        int32_t gainCount_tmp = device->getGainCount();

        if(gainCount != gainCount_tmp) {
            gainCount = gainCount_tmp;
            emit gainCountChanged(gainCount);
        }
    }
}

bool CRadioController::recorderAvailable()
{
    return device && device->recordFormat() != CRecordFormat::None;
}

QString CRadioController::recorderFormat()
{
    return device ? QString(CVirtualInput::recordFormatName(device->recordFormat())) : QString();
}

double CRadioController::recorderBytesPerSecond()
{
    return device ? device->recordBytesPerSecond() : 0;
}

QString CRadioController::recordFolder() const
{
    QSettings settings;
    return settings.value("rawRecorderFolder",
            QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).toString();
}

void CRadioController::setRecordFolder(const QString& folder)
{
    // A FolderDialog gives a URL
    const QUrl url(folder);
    const QString path = url.isLocalFile() ? url.toLocalFile() : folder;
    if (path == recordFolder())
        return;

    QSettings settings;
    settings.setValue("rawRecorderFolder", path);
    emit recordFolderChanged();
}

qint64 CRadioController::freeDiskSpace() const
{
    const QStorageInfo storage(recordFolder());
    return storage.isValid() ? storage.bytesAvailable() : -1;
}

bool CRadioController::startRecording(int durationSeconds)
{
    if (isRecording)
        return false;

    if (!recorderAvailable()) {
        emit recordingFinished(QString(), tr("This input can't be recorded."), true);
        return false;
    }

    const QString folder = recordFolder();
    if (!QDir().mkpath(folder)) {
        emit recordingFinished(QString(), tr("Can't create the folder %1.").arg(folder), true);
        return false;
    }

    // welle-io_<channel>_<date>.<format>.iq, the RAW file input recognises the format
    QString name = "welle-io_";
    if (!currentChannel.isEmpty() && device->getID() != CDeviceID::RAWFILE)
        name += currentChannel + "_";
    name += QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    const QString extension = "." + recorderFormat() + ".iq";

    QString path = QDir(folder).filePath(name + extension);
    for (int i = 2; QFileInfo::exists(path); i++)
        path = QDir(folder).filePath(name + "-" + QString::number(i) + extension);

    const uint64_t maxBytes = uint64_t(std::max(durationSeconds, 0) * recorderBytesPerSecond());
    std::string error;
    if (!device->startRecording(path.toStdString(), maxBytes, error)) {
        emit recordingFinished(path, tr("Recording failed: %1").arg(QString::fromStdString(error)), true);
        return false;
    }

    qDebug() << "RadioController: Recording to" << path;
    isRecording = true;
    recordDuration = std::max(durationSeconds, 0);
    recordFile = path;
    recordedBytes = 0;
    recordDroppedBytes = 0;
    recordTimer.start(250);
    emit recordingChanged();
    emit recordingProgress();
    return true;
}

void CRadioController::stopRecording()
{
    finishRecording(QString());
}

void CRadioController::finishRecording(const QString& reason, bool isError)
{
    // stop() is also called from the input thread (onInputFailure())
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this, reason, isError]() { finishRecording(reason, isError); },
                Qt::QueuedConnection);
        return;
    }

    if (!isRecording)
        return;

    QString message = reason;
    recordTimer.stop();
    if (device) {
        device->stopRecording();
        recordedBytes = qint64(device->recordedBytes());
        recordDroppedBytes = qint64(device->droppedRecordBytes());

        const std::string error = device->recordError();
        if (!error.empty()) {
            message = tr("Recording failed: %1").arg(QString::fromStdString(error));
            isError = true;
        }
    }

    qDebug() << "RadioController: Recording finished" << recordFile << recordedBytes << "bytes";
    isRecording = false;
    emit recordingProgress();
    emit recordingChanged();
    emit recordingFinished(recordFile, message, isError);
}

void CRadioController::recordTimerTimeout()
{
    if (!device)
        return;

    recordedBytes = qint64(device->recordedBytes());
    recordDroppedBytes = qint64(device->droppedRecordBytes());
    emit recordingProgress();

    // Duration reached or write error
    if (!device->isRecording())
        finishRecording(QString());
}

DABParams& CRadioController::getParams()
{
    static DABParams dummyParams(1);

    if(radioReceiver)
        return radioReceiver->getParams();
    else
        return dummyParams;
}

int CRadioController::getCurrentFrequency()
{
    return currentFrequency;
}

std::vector<float> CRadioController::getImpulseResponse()
{
    std::lock_guard<std::mutex> lock(impulseResponseBufferMutex);
    auto buf = std::move(impulseResponseBuffer);
    return buf;
}

std::vector<DSPCOMPLEX> CRadioController::getSignalProbe()
{
    int16_t T_u = getParams().T_u;

    if (device) {
        return device->getSpectrumSamples(T_u);
    }
    else {
        std::vector<DSPCOMPLEX> dummyBuf(static_cast<std::vector<DSPCOMPLEX>::size_type>(T_u));
        return dummyBuf;
    }
}

std::vector<DSPCOMPLEX> CRadioController::getNullSymbol()
{
    std::lock_guard<std::mutex> lock(nullSymbolBufferMutex);
    auto buf = std::move(nullSymbolBuffer);
    return buf;
}

std::vector<DSPCOMPLEX> CRadioController::getConstellationPoint()
{
    std::lock_guard<std::mutex> lock(constellationPointBufferMutex);
    auto buf = std::move(constellationPointBuffer);
    return buf;
}

/********************
 * Private methods  *
 ********************/
void CRadioController::initialise(void)
{
    for (const auto& param_value : deviceParametersString) {
        device->setDeviceParam(param_value.first, param_value.second);
    }

    for (const auto param_value : deviceParametersInt) {
        device->setDeviceParam(param_value.first, param_value.second);
    }

    gainCount = device->getGainCount();
    emit gainCountChanged(gainCount);
    emit deviceReady();

    if (!isAGC) { // Manual AGC
        device->setAgc(false);
        currentManualGainValue = device->setGain(currentManualGain);
        emit gainValueChanged(currentManualGainValue);

        qDebug() << "RadioController:" << "AGC off";
    }
    else {
        device->setAgc(true);
        qDebug() << "RadioController:" << "AGC on";
    }

    audio.setVolume(currentVolume);

    deviceName = QString::fromStdString(device->getDescription());
    emit deviceNameChanged();

    deviceId = device->getID();
    emit deviceIdChanged();

    if(isAutoPlay) {
        play(autoChannel, tr("Playing last station"), autoService);
    }
}

void CRadioController::resetTechnicalData(void)
{
    currentChannel = tr("Unknown");
    emit channelChanged();

    currentEId = 0;
    currentEnsembleLabel = "";
    emit ensembleChanged();
    emit ensembleIdChanged();

    currentFrequency = 0;
    emit frequencyChanged();

    currentService = 0;
    emit stationChanged();

    currentStationType = "";
    emit stationTypChanged();

    currentLanguageType = "";
    emit languageTypeChanged();

    currentTitle = tr("No Station");
    emit titleChanged();

    currentText = "";
    emit textChanged();

    isPlaying = false;
    emit isPlayingChanged(isPlaying);

    errorMsg = "";
    isSync = false;
    emit isSyncChanged(isSync);
    isFICCRC = false;
    emit isFICCRCChanged(isFICCRC);
    isSignal = false;
    emit isSignalChanged(isSignal);
    snr = 0;
    emit snrChanged(snr);
    frequencyCorrection = 0;
    emit frequencyCorrectionChanged(frequencyCorrection);
    frequencyCorrectionPpm = NAN;
    emit frequencyCorrectionPpmChanged(frequencyCorrectionPpm);
    bitRate = 0;
    emit bitRateChanged(bitRate);
    audioSampleRate = 0;
    isDAB = true;
    emit isDABChanged(isDAB);
    frameErrors = 0;
    emit frameErrorsChanged(frameErrors);
    rsUncorrectedErrors = 0;
    emit rsUncorrectedErrorsChanged(this->rsUncorrectedErrors);
    emit rsCorrectedErrorsChanged(this->rsCorrectedErrors);
    aaErrors = 0;
    emit aacErrorsChanged(aaErrors);

    resetPad();
}

bool CRadioController::deviceRestart()
{
    bool isPlay = false;

    if(device) {
        isPlay = device->restart();
    } else {
        return false;
    }

    if(!isPlay) {
        qDebug() << "RadioController:" << "Radio device is not ready or does not exist.";
        emit showErrorMessage(tr("Radio device is not ready or does not exist."));
        return false;
    }

    labelTimer.start(40);
    setInputRunning(true);
    return true;
}

void CRadioController::setInputRunning(bool running)
{
    if (isInputRunning != running) {
        isInputRunning = running;
        emit isInputRunningChanged();
    }
}

/*****************
 * Public slots *
 *****************/
void CRadioController::ensembleId(quint16 eId)
{
    qDebug() << "RadioController: ID of ensemble:" << Qt::hex << eId;

    if (currentEId == eId)
        return;

    currentEId = eId;
    emit ensembleIdChanged();

    //auto label = radioReceiver->getEnsembleLabel();
    //currentEnsembleLabel = QString::fromStdString(label.utf8_label());

    //emit ensembleChanged();
}

void CRadioController::ensembleLabel(DabLabel& label)
{
    QString newLabel = QString::fromStdString(label.utf8_label());

    if (currentEnsembleLabel == newLabel)
        return;

    qDebug() << "RadioController: Label of ensemble:" << newLabel;
    currentEnsembleLabel = newLabel;

    emit ensembleChanged();
}

void CRadioController::setErrorMessage(QString Text)
{
    errorMsg = Text;
    emit showErrorMessage(Text);
}

void CRadioController::setErrorMessage(const std::string& head, const std::string& text)
{
    if (text.empty()) {
        setErrorMessage(tr(head.c_str()));
    }
    else {
        setErrorMessage(tr(head.c_str()) + ": " + QString::fromStdString(text));
    }
}

void CRadioController::setInfoMessage(QString Text)
{
    emit showInfoMessage(Text);
}

/********************
 * private slots *
 ********************/
void CRadioController::labelTimerTimeout()
{
    if (radioReceiver and not pendingLabels.empty()) {
        const auto sId = pendingLabels.front();
        pendingLabels.pop_front();

        std::string label;

        auto srv = radioReceiver->getService(sId);
        if (srv.serviceId != 0) {
            label = srv.serviceLabel.utf8_label();
        }

        if (not label.empty()) {
            const auto qlabel = QString::fromStdString(label);
            emit newStationNameReceived(qlabel, sId, currentChannel);
            qDebug() << "RadioController: Found service " << qPrintable(QString::number(sId, 16).toUpper()) << qlabel;

            if (currentService == sId) {
                currentTitle = qlabel;
                emit titleChanged();
            }
        }
        else {
            // Rotate pending labels to avoid getting stuck on a failing one
            pendingLabels.push_back(sId);
        }
    }
}

void CRadioController::gainTimerTimeout()
{
    /* BUFFER_ERRORS_UI: proposal pending maintainer approval.
    const auto stats = device ? device->bufferStats() : CVirtualInput::BufferStats{};
    if (bufferErrors != stats.errors) {
        bufferErrors = stats.errors;
        emit bufferErrorsChanged();
    }
    */

    const int index = device ? device->getGainIndex() : -1;
    const float value = index >= 0 ? device->getGain() : 0.0f;

    if (currentDeviceGain != index) {
        currentDeviceGain = index;
        emit deviceGainChanged(currentDeviceGain);
    }
    if (currentDeviceGainValue != value) {
        currentDeviceGainValue = value;
        emit deviceGainValueChanged(currentDeviceGainValue);
    }
}

void CRadioController::spiTimerTimeout()
{
    // The SPI components are known once the FIC is complete. Calling
    // startSpiDecoding() again does not restart running decoders.
    if (radioReceiver && !isChannelScan) {
        int state = spiState;
        if (radioReceiver->startSpiDecoding(*this) > 0) {
            state = SpiAvailable;
        }
        else if (isSync && ++spiSyncedTicks >= 5) {
            // 15 s with sync are enough to receive the complete FIC
            state = SpiNotAvailable;
        }

        if (spiState != state) {
            spiState = state;
            emit spiStateChanged();
        }
    }
}

void CRadioController::resetSpiState()
{
    spiState = SpiSearching;
    spiSyncedTicks = 0;
    spiLogoServices.clear();
    spiLogoCount = 0;
    emit spiStateChanged();
    emit spiLogoCountChanged();
}

void CRadioController::stationTimerTimeout()
{
    if (!radioReceiver)
        return;

    const auto services = radioReceiver->getServiceList();

    for (const auto& s : services) {
        if (s.serviceId == currentService) {
            const auto comps = radioReceiver->getComponents(s);
            for (const auto& sc : comps) {
                if (sc.transportMode() == TransportMode::Audio && (
                        sc.audioType() == AudioServiceComponentType::DAB ||
                        sc.audioType() == AudioServiceComponentType::DABPlus) ) {
                    const auto& subch = radioReceiver->getSubchannel(sc);

                    if (not subch.valid()) {
                        return;
                    }

                    // We found the station inside the signal, lets stop the timer
                    stationTimer.stop();

                    std::string dumpFileName;
                    if (commandLineOptions["dumpFileName"] != "") {
                        dumpFileName = commandLineOptions["dumpFileName"].toString().toStdString();
                    }

                    bool success = radioReceiver->playSingleProgramme(*this, dumpFileName, s);
                    if (!success) {
                        qDebug() << "Selecting service failed";
                    }
                    else {
                        updateServiceInfo();

                        bitRate = subch.bitrate();
                        emit bitRateChanged(bitRate);

                        if (sc.audioType() == AudioServiceComponentType::DABPlus)
                            isDAB = false;
                        else
                            isDAB = true;
                        emit isDABChanged(isDAB);
                    }

                    return;
                }
            }
        }
    }
}

void CRadioController::updateServiceInfo()
{
    // Only for a service that has been started
    if (!radioReceiver || currentService == 0 || stationTimer.isActive())
        return;

    const auto s = radioReceiver->getService(currentService);
    if (s.serviceId == 0)
        return;

    const QString stationType = DABConstants::getProgramTypeName(s.programType);
    if (stationType != currentStationType) {
        currentStationType = stationType;
        emit stationTypChanged();
    }

    const QString languageType = DABConstants::getLanguageName(s.language);
    if (languageType != currentLanguageType) {
        currentLanguageType = languageType;
        emit languageTypeChanged();
    }
}

void CRadioController::channelTimerTimeout(void)
{
    channelTimer.stop();

    if(isChannelScan)
        nextChannel(false);
}

void CRadioController::displayDateTime(const dab_date_time_t& dateTime)
{
    QDate Date;
    QTime Time;

    Time.setHMS(dateTime.hour, dateTime.minutes, dateTime.seconds);
    currentDateTime.setTime(Time);

    Date.setDate(dateTime.year, dateTime.month, dateTime.day);
    currentDateTime.setDate(Date);

    // int OffsetFromUtc = dateTime.hourOffset * 3600 +
    //                     dateTime.minuteOffset * 60;
    currentDateTime.setTimeZone(QTimeZone::utc());

    emit dateTimeChanged(currentDateTime);
}

void CRadioController::nextChannel(bool isWait)
{
    if (isWait) { // It might be a channel, wait 10 seconds
        channelTimer.start(10000);
    }
    else {
        auto Channel = QString::fromStdString(channels.getNextChannel());

        if(!Channel.isEmpty()) {
            setChannel(Channel, true);

            int index = channels.getCurrentIndex() + 1;

            currentTitle = tr("Scanning") + " ... " + Channel
                    + " (" + QString::number(index * 100 / NUMBEROFCHANNELS) + "%)";
            emit titleChanged();

            emit scanProgress(index);
        }
        else {
            stopScan();
        }
    }
}

/*********************
 * Backend callbacks *
 *********************/
void CRadioController::onServiceDetected(uint32_t sId)
{
    // you may not call radioReceiver->getService() because it internally holds the FIG mutex.
    emit serviceDetected(sId);
}

void CRadioController::serviceId(quint32 sId)
{
    if (isChannelScan == true) {
        stationCount++;
        currentText = tr("Found channels") + ": " + QString::number(stationCount);
        emit textChanged();
    }

    if (sId <= 0xFFFF) {
        // Exclude data services from the list
        pendingLabels.push_back(sId);
    }
}

void CRadioController::onNewEnsemble(quint16 eId)
{
    emit ensembleIdUpdated(eId);
}

void CRadioController::onSetEnsembleLabel(DabLabel& label)
{
    emit ensembleLabelUpdated(label);
}

void CRadioController::onDateTimeUpdate(const dab_date_time_t& dateTime)
{
    emit dateTimeUpdated(dateTime);
}

void CRadioController::onFIBDecodeSuccess(bool crcCheckOk, const uint8_t* fib)
{
    (void)fib;
    if (isFICCRC == crcCheckOk)
        return;
    isFICCRC = crcCheckOk;
    emit isFICCRCChanged(isFICCRC);
}

void CRadioController::onNewImpulseResponse(std::vector<float>&& data)
{
    std::lock_guard<std::mutex> lock(impulseResponseBufferMutex);
    impulseResponseBuffer = std::move(data);
}

void CRadioController::onConstellationPoints(std::vector<DSPCOMPLEX>&& data)
{
    std::lock_guard<std::mutex> lock(constellationPointBufferMutex);
    constellationPointBuffer = std::move(data);
}

void CRadioController::onNewNullSymbol(std::vector<DSPCOMPLEX>&& data)
{
    std::lock_guard<std::mutex> lock(nullSymbolBufferMutex);
    nullSymbolBuffer = std::move(data);
}

void CRadioController::onTIIMeasurement(tii_measurement_t&& m)
{
    qDebug().noquote() << "TII comb " << m.comb <<
        " pattern " << m.pattern <<
        " delay " << m.delay_samples <<
        "= " << m.getDelayKm() << " km" <<
        " with error " << m.error;
}

void CRadioController::onMessage(message_level_t level, const std::string& text, const std::string& text2)
{
    QString fullText;
    if (text2.empty())
      fullText = tr(text.c_str());
    else
      fullText = tr(text.c_str()) + QString::fromStdString(text2);
    
    switch (level) {
        case message_level_t::Information:
            emit showInfoMessage(fullText);
            break;
        case message_level_t::Error:
            emit showErrorMessage(fullText);
            break;
    }
}

void CRadioController::onSNR(float snr)
{
    if (this->snr == snr)
        return;
    this->snr = snr;
    emit snrChanged(this->snr);
}

void CRadioController::onFrequencyCorrectorChange(int fine, int coarse)
{
    if (frequencyCorrection == coarse + fine)
        return;
    frequencyCorrection = coarse + fine;
    emit frequencyCorrectionChanged(frequencyCorrection);

    if (currentFrequency != 0)
        frequencyCorrectionPpm = -1000000.0f * static_cast<float>(frequencyCorrection) / static_cast<float>(currentFrequency);
    else
        frequencyCorrectionPpm = NAN;
    emit frequencyCorrectionPpmChanged(frequencyCorrectionPpm);
}

void CRadioController::onSyncChange(char isSync)
{
    bool sync = (isSync == SYNCED) ? true : false;
    if (this->isSync == sync)
        return;
    this->isSync = sync;
    emit isSyncChanged(isSync);
}

void CRadioController::onSignalPresence(bool isSignal)
{
    if (this->isSignal != isSignal) {
        this->isSignal = isSignal;
        emit isSignalChanged(isSignal);
    }

    if (isChannelScan)
        emit switchToNextChannel(isSignal);
}

void CRadioController::onNewAudio(std::vector<int16_t>&& audioData, int sampleRate, const std::string& mode)
{
    audioBuffer.putDataIntoBuffer(audioData.data(), static_cast<int32_t>(audioData.size()));

    if (audioSampleRate != sampleRate) {
        qDebug() << "RadioController: Audio sample rate" <<  sampleRate << "Hz, mode=" <<
            QString::fromStdString(mode);
        audioSampleRate = sampleRate;

        audio.setRate(sampleRate);
    }

    if (audioMode != QString::fromStdString(mode)) {
        audioMode = QString::fromStdString(mode);
        emit audioModeChanged(audioMode);
    }
}

void CRadioController::onFrameErrors(int frameErrors)
{
    if (this->frameErrors == frameErrors)
        return;
    this->frameErrors = frameErrors;
    emit frameErrorsChanged(this->frameErrors);
}

void CRadioController::onRsErrors(bool uncorrectedErrors, int numCorrectedErrors)
{
    if (this->rsUncorrectedErrors != uncorrectedErrors)
    {
        this->rsUncorrectedErrors = uncorrectedErrors;
        emit rsUncorrectedErrorsChanged(this->rsUncorrectedErrors);
    }

    if (this->rsCorrectedErrors != numCorrectedErrors)
    {
        this->rsCorrectedErrors = numCorrectedErrors;
        emit rsCorrectedErrorsChanged(this->rsCorrectedErrors);
    }
}

void CRadioController::onAacErrors(int aacErrors)
{
    if (this->aaErrors == aacErrors)
        return;
    this->aaErrors = aacErrors;
    emit aacErrorsChanged(this->aaErrors);
}

void CRadioController::onNewDynamicLabel(const std::string& label)
{
    // Called from the decoder thread, deliver in the GUI thread
    const auto qlabel = QString::fromUtf8(label.c_str());
    const uint32_t generation = padGeneration;
    QMetaObject::invokeMethod(this, [this, qlabel, generation]() {
        if (generation == padGeneration && currentText != qlabel) {
            currentText = qlabel;
            emit textChanged();
        }
    }, Qt::QueuedConnection);
}

void CRadioController::onMOT(const mot_file_t& mot_file)
{
    // Called from the decoder thread, deliver in the GUI thread
    const uint32_t generation = padGeneration;
    QMetaObject::invokeMethod(this, [this, mot_file, generation]() {
        if (generation == padGeneration)
            emit motChanged(mot_file);
    }, Qt::QueuedConnection);
}

void CRadioController::onServiceLogo(const service_logo_t& logo)
{
    // Called from the decoder thread, the signal is queued to the GUI thread
    qDebug() << "RadioController: Logo for service" << qPrintable(QString::number(logo.sId, 16).toUpper())
             << logo.width << "x" << logo.height << logo.data.size() << "bytes";
    emit serviceLogoReceived(logo.sId, QByteArray(reinterpret_cast<const char*>(logo.data.data()), logo.data.size()));
}

void CRadioController::onPADLengthError(size_t announced_xpad_len, size_t xpad_len)
{
    qDebug() << "X-PAD length mismatch, expected:" << announced_xpad_len << " effective:" << xpad_len;
}

void CRadioController::onInputFailure()
{
    stop();
}

void CRadioController::onRestartService()
{
    emit restartServiceRequested();
}

void CRadioController::restartService(void)
{
    setService(currentService, true);
}

void CRadioController::resetPad(void)
{
    // Slides and DLS that are still queued belong to the previous service
    ++padGeneration;
    emit motReseted();
}
