
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <driver/i2s.h>
#include <esp_idf_version.h>
// definee everything
#define MIC_BCLK 4
#define MIC_WS 5
#define MIC_DATA 6

#define SD_CS 10
#define SD_MOSI 11
#define SD_MISO 12
#define SD_SCK 13

#define BUTTON_PIN 8
#define LED_PIN 7

#define SAMPLE_RATE 16000
#define BUFFER_SIZE 256

i2s_port_t i2sPort = I2S_NUM_0;

File audioFile;

bool recording = false;
uint32_t audioDataBytes = 0;

int32_t rawSamples[BUFFER_SIZE];
int16_t audioSamples[BUFFER_SIZE];

bool lastButtonReading = HIGH;
bool stableButtonState = HIGH;
unsigned long lastDebounceTime = 0;

void write16(File &file, uint16_t value) {
  uint8_t data[2] = {
    (uint8_t)(value & 0xFF),
    (uint8_t)((value >> 8) & 0xFF)
  };
  file.write(data, 2);
}

void write32(File &file, uint32_t value) {
  uint8_t data[4] = {
    (uint8_t)(value & 0xFF),
    (uint8_t)((value >> 8) & 0xFF),
    (uint8_t)((value >> 16) & 0xFF),
    (uint8_t)((value >> 24) & 0xFF)
  };
  file.write(data, 4);
}

void writeFourCC(File &file, const char *text) {
  file.write((const uint8_t *)text, 4);
}

void writeWavHeader(File &file, uint32_t dataSize) {
  file.seek(0);

  writeFourCC(file, "RIFF");
  write32(file, dataSize + 36);
  writeFourCC(file, "WAVE");

  writeFourCC(file, "fmt ");
  write32(file, 16);
  write16(file, 1);
  write16(file, 1);
  write32(file, SAMPLE_RATE);
  write32(file, SAMPLE_RATE * 2);
  write16(file, 2);
  write16(file, 16);

  writeFourCC(file, "data");
  write32(file, dataSize);
}

bool initializeMicrophone() {
  i2s_config_t config = {};

  config.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
  config.sample_rate = SAMPLE_RATE;
  config.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT;
  config.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;

#if ESP_IDF_VERSION_MAJOR >= 5
  config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
#else
  config.communication_format = I2S_COMM_FORMAT_I2S;
#endif

  config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  config.dma_buf_count = 8;
  config.dma_buf_len = BUFFER_SIZE;
  config.use_apll = false;
  config.tx_desc_auto_clear = false;
  config.fixed_mclk = 0;

  if (i2s_driver_install(i2sPort, &config, 0, NULL) != ESP_OK) {
    return false;
  }

  i2s_pin_config_t pins = {};

  pins.bck_io_num = MIC_BCLK;
  pins.ws_io_num = MIC_WS;
  pins.data_out_num = I2S_PIN_NO_CHANGE;
  pins.data_in_num = MIC_DATA;

  if (i2s_set_pin(i2sPort, &pins) != ESP_OK) {
    return false;
  }

  i2s_zero_dma_buffer(i2sPort);

  return true;
}

bool createRecording() {
  char filename[20];

  for (int i = 1; i <= 9999; i++) {
    snprintf(filename, sizeof(filename), "/REC%04d.WAV", i);

    if (!SD.exists(filename)) {
      audioFile = SD.open(filename, FILE_WRITE);

      if (!audioFile) {
        return false;
      }

      audioDataBytes = 0;
      writeWavHeader(audioFile, 0);

      return true;
    }
  }

  return false;
}

void startRecording() {
  if (!createRecording()) {
    digitalWrite(LED_PIN, LOW);
    return;
  }

  recording = true;
  digitalWrite(LED_PIN, HIGH);
  i2s_zero_dma_buffer(i2sPort);

  Serial.println("Recording started");
}

void stopRecording() {
  if (!recording) {
    return;
  }

  recording = false;
  digitalWrite(LED_PIN, LOW);

  writeWavHeader(audioFile, audioDataBytes);

  audioFile.close();

  Serial.println("Recording saved");
}

bool buttonPressed() {
  bool reading = digitalRead(BUTTON_PIN);

  if (reading != lastButtonReading) {
    lastDebounceTime = millis();
    lastButtonReading = reading;
  }

  if ((millis() - lastDebounceTime) > 35) {
    if (reading != stableButtonState) {
      stableButtonState = reading;

      if (stableButtonState == LOW) {
        return true;
      }
    }
  }

  return false;
}

void recordAudio() {
  size_t bytesRead = 0;

  esp_err_t result = i2s_read(
    i2sPort,
    rawSamples,
    sizeof(rawSamples),
    &bytesRead,
    20 / portTICK_PERIOD_MS
  );

  if (result != ESP_OK || bytesRead == 0) {
    return;
  }

  size_t sampleCount = bytesRead / sizeof(int32_t);

  for (size_t i = 0; i < sampleCount; i++) {
    audioSamples[i] = (int16_t)(rawSamples[i] >> 16);
  }

  size_t bytesToWrite = sampleCount * sizeof(int16_t);
  size_t bytesWritten = audioFile.write(
    (const uint8_t *)audioSamples,
    bytesToWrite
  );

  audioDataBytes += bytesWritten;

  if (bytesWritten != bytesToWrite) {
    Serial.println("SD write error");
    stopRecording();
  }

  if (audioDataBytes >= 0xFFFFFF00) {
    stopRecording();
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);

  digitalWrite(LED_PIN, LOW);

  SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);

  if (!SD.begin(SD_CS, SPI, 10000000)) {
    Serial.println("SD card initialization failed");
    while (true) {
      delay(1000);
    }
  }

  Serial.println("SD card initialized");

  if (!initializeMicrophone()) {
    Serial.println("Microphone initialization failed");
    while (true) {
      delay(1000);
    }
  }

  Serial.println("Audio recorder ready");
  Serial.println("Press button to start or stop recording");
}

void loop() {
  if (buttonPressed()) {
    if (recording) {
      stopRecording();
    } else {
      startRecording();
    }
  }

  if (recording) {
    recordAudio();
  }
}
