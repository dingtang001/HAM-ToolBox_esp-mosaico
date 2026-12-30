/* Included by app_media.c: Robot36 receive/transmit over the ES8311 codec. */
#define SSTV_AUDIO_RATE 8000
#define SSTV_TOTAL_SAMPLES (SSTV_TX_HEADER_SAMPLES + 240u * SSTV_TX_LINE_SAMPLES + 800u)
#define SSTV_RECORD_PATH "/nand/ham_toolbox/sstv_last.wav"
#define SSTV_RECORD_MAX_SECONDS 120u
#define SSTV_RECORD_MAX_SAMPLES (SSTV_AUDIO_RATE * SSTV_RECORD_MAX_SECONDS)

static void sstv_le16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value & 0xffu);
    out[1] = (uint8_t)(value >> 8);
}

static void sstv_le32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value & 0xffu);
    out[1] = (uint8_t)((value >> 8) & 0xffu);
    out[2] = (uint8_t)((value >> 16) & 0xffu);
    out[3] = (uint8_t)((value >> 24) & 0xffu);
}

static uint32_t sstv_read_le32(const uint8_t *in)
{
    return (uint32_t)in[0] | ((uint32_t)in[1] << 8) |
           ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
}

static void sstv_wav_header(uint8_t header[44], uint32_t data_bytes)
{
    memcpy(header, "RIFF", 4);
    sstv_le32(header + 4, 36u + data_bytes);
    memcpy(header + 8, "WAVE", 4);
    memcpy(header + 12, "fmt ", 4);
    sstv_le32(header + 16, 16u);
    sstv_le16(header + 20, 1u);
    sstv_le16(header + 22, 1u);
    sstv_le32(header + 24, SSTV_AUDIO_RATE);
    sstv_le32(header + 28, SSTV_AUDIO_RATE * 2u);
    sstv_le16(header + 32, 2u);
    sstv_le16(header + 34, 16u);
    memcpy(header + 36, "data", 4);
    sstv_le32(header + 40, data_bytes);
}

static void sstv_record_open(void)
{
    s_media.sstv_record_file = NULL;
    s_media.sstv_record_samples = 0;
    if (mosaico_nand_storage_mount(NULL) != ESP_OK) return;
    FILE *file = fopen(SSTV_RECORD_PATH, "wb");
    if (!file) return;
    uint8_t header[44];
    sstv_wav_header(header, 0);
    if (fwrite(header, 1, sizeof(header), file) != sizeof(header)) {
        fclose(file);
        return;
    }
    s_media.sstv_record_file = file;
    lock_media();
    s_media.sstv.recording = true;
    s_media.sstv.has_recording = false;
    s_media.sstv.recording_ms = 0;
    unlock_media();
}

static void sstv_record_append(const int16_t *pcm, size_t samples)
{
    if (!s_media.sstv_record_file || !pcm || samples == 0 ||
            s_media.sstv_record_samples >= SSTV_RECORD_MAX_SAMPLES) return;
    uint32_t remaining = SSTV_RECORD_MAX_SAMPLES - s_media.sstv_record_samples;
    if (samples > remaining) samples = remaining;
    const size_t written = fwrite(pcm, sizeof(int16_t), samples, s_media.sstv_record_file);
    s_media.sstv_record_samples += (uint32_t)written;
    const uint32_t ms = (uint32_t)((uint64_t)s_media.sstv_record_samples * 1000u / SSTV_AUDIO_RATE);
    s_media.sstv.recording_ms = ms;
}

static bool sstv_record_close(void)
{
    FILE *file = s_media.sstv_record_file;
    const uint32_t bytes = s_media.sstv_record_samples * sizeof(int16_t);
    s_media.sstv_record_file = NULL;
    if (!file) return false;
    uint8_t header[44];
    sstv_wav_header(header, bytes);
    (void)fseek(file, 0, SEEK_SET);
    (void)fwrite(header, 1, sizeof(header), file);
    (void)fclose(file);
    if (bytes > 0) (void)mosaico_nand_storage_reclaim();
    lock_media();
    s_media.sstv.recording = false;
    s_media.sstv.has_recording = bytes > 0;
    s_media.sstv.recording_ms = (uint32_t)((uint64_t)bytes * 1000u /
                                           (SSTV_AUDIO_RATE * sizeof(int16_t)));
    unlock_media();
    return bytes > 0;
}

static uint16_t sstv_rgb565(int r, int g, int b)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static bool sstv_synth_row(void *ctx, unsigned row, uint8_t *out)
{
    (void)ctx;
    if (!out || row >= 240) return false;
    static const uint16_t bars[] = {
        0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F,
    };
    for (unsigned x = 0; x < 320; ++x) {
        uint16_t color;
        if (x < 8 || x >= 312 || row < 8 || row >= 232) {
            color = sstv_rgb565(81, 214, 196);
        } else if (row >= 28 && row < 125) {
            color = bars[(x - 8) / 48 < 7 ? (x - 8) / 48 : 6];
        } else if (row < 28) {
            color = sstv_rgb565(8, 19, 27);
        } else if (row >= 164 && row < 212) {
            const unsigned cell = ((x - 8) / 20 + (row - 164) / 16) & 1u;
            color = cell ? sstv_rgb565(255, 180, 84) : sstv_rgb565(8, 19, 27);
        } else {
            const int r = 30 + (int)(x * 140 / 320);
            const int g = 35 + (int)((row - 125) * 140 / 39);
            color = sstv_rgb565(r, g, 90 + (int)(x * 100 / 320));
        }
        out[x * 2] = (uint8_t)(color & 0xff);
        out[x * 2 + 1] = (uint8_t)(color >> 8);
    }
    return true;
}

static bool sstv_row_reader(void *ctx, unsigned row, uint8_t *out)
{
    media_context_t *media = ctx;
    if (media && media->sstv.camera_source && media->sstv.camera_ready &&
            media->sstv_camera_image && row < SSTV_HEIGHT) {
        memcpy(out, media->sstv_camera_image + row * SSTV_WIDTH * SSTV_BPP,
               SSTV_WIDTH * SSTV_BPP);
        return true;
    }
    if (media && media->sstv_decoder && media->sstv_decoder->status == SSTV_COMPLETE) {
        memcpy(out, media->sstv_decoder->image + row * SSTV_WIDTH * SSTV_BPP,
               SSTV_WIDTH * SSTV_BPP);
        return true;
    }
    return sstv_synth_row(ctx, row, out);
}

static void sstv_set_status(const char *text, bool receiving, bool transmitting, int progress)
{
    lock_media();
    copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), text);
    s_media.sstv.receiving = receiving;
    s_media.sstv.transmitting = transmitting;
    s_media.sstv.progress = progress;
    unlock_media();
}

static void sstv_wait_stopped(void)
{
    if (!s_media.sstv_task) return;
    atomic_store(&s_media.sstv_stop, true);
    for (int i = 0; i < 120 && s_media.sstv_task; ++i) vTaskDelay(pdMS_TO_TICKS(10));
}

static void stop_sstv_task(void)
{
    sstv_wait_stopped();
}

static void sstv_rx_task(void *arg)
{
    (void)arg;
    lock_media();
    const bool opened = open_input_locked(SSTV_AUDIO_RATE);
    if (opened) sstv_decoder_init(s_media.sstv_decoder);
    copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
              opened ? "等待 Robot36 VIS 信号…" : "麦克风不可用");
    s_media.sstv.receiving = opened;
    s_media.sstv.transmitting = false;
    s_media.sstv.progress = 0;
    s_media.sstv.decoder_status = opened ? SSTV_WAITING : SSTV_INTERRUPTED;
    unlock_media();
    if (opened) sstv_record_open();
    while (opened && !atomic_load(&s_media.sstv_stop)) {
        int got;
        lock_media();
        got = esp_codec_dev_read(s_media.microphone, s_media.audio_buf,
                                 MIC_CHUNK_SAMPLES * sizeof(int16_t));
        if (got > 0) sstv_record_append(s_media.audio_buf, (size_t)got / sizeof(int16_t));
        sstv_decoder_feed(s_media.sstv_decoder, s_media.audio_buf, MIC_CHUNK_SAMPLES);
        const sstv_status_t status = s_media.sstv_decoder->status;
        s_media.sstv.decoder_status = (int)status;
        s_media.sstv.has_image = status == SSTV_COMPLETE;
        if (status == SSTV_WAITING) {
            copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
                      s_media.sstv_record_file ? "等待 VIS · 录音中" : "等待 Robot36 VIS 信号…");
            s_media.sstv.progress = 0;
        } else if (status == SSTV_RECEIVING) {
            const unsigned lines = s_media.sstv_decoder->lines;
            s_media.sstv.progress = lines > 240 ? 99 : (int)(lines * 100 / 240);
            if (s_media.sstv_record_file) {
                snprintf(s_media.sstv.status, sizeof(s_media.sstv.status),
                         "接收 %u/240 · 录音中", lines > 240 ? 240u : lines);
            } else {
                snprintf(s_media.sstv.status, sizeof(s_media.sstv.status),
                         "正在接收 Robot36：%u / 240 行", lines > 240 ? 240u : lines);
            }
        } else if (status == SSTV_COMPLETE) {
            s_media.sstv.progress = 100;
            s_media.sstv.receiving = false;
            s_media.sstv.has_image = true;
            s_media.sstv.camera_source = false;
            copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "Robot36 接收完成");
        }
        unlock_media();
        if (got <= 0) vTaskDelay(pdMS_TO_TICKS(10));
        if (s_media.sstv.decoder_status == SSTV_COMPLETE) break;
    }
    const bool recorded = sstv_record_close();
    lock_media();
    close_input_locked();
    const bool complete = s_media.sstv.decoder_status == SSTV_COMPLETE;
    if (!complete) {
        sstv_decoder_break(s_media.sstv_decoder);
        s_media.sstv.decoder_status = SSTV_INTERRUPTED;
        copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
                  recorded ? "接收已停止 · 录音已保存" : "接收已停止");
    } else if (recorded) {
        copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
                  "Robot36 接收完成 · 录音已保存");
    }
    s_media.sstv.receiving = false;
    unlock_media();
    atomic_store(&s_media.sstv_task_running, false);
    s_media.sstv_task = NULL;
    vTaskDelete(NULL);
}

static void sstv_replay_task(void *arg)
{
    (void)arg;
    bool complete = false;
    FILE *file = NULL;
    uint32_t data_bytes = 0;
    uint8_t header[44];
    if (mosaico_nand_storage_mount(NULL) == ESP_OK) file = fopen(SSTV_RECORD_PATH, "rb");
    if (!file) {
        lock_media();
        copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "没有可用录音");
        unlock_media();
        goto done;
    }
    if (fread(header, 1, sizeof(header), file) != sizeof(header) ||
            memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0 ||
            memcmp(header + 36, "data", 4) != 0) {
        fclose(file);
        lock_media();
        copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "录音文件格式无效");
        unlock_media();
        goto done;
    }
    data_bytes = sstv_read_le32(header + 40);
    sstv_decoder_init(s_media.sstv_decoder);
    lock_media();
    s_media.sstv.receiving = false;
    s_media.sstv.transmitting = false;
    s_media.sstv.has_image = false;
    s_media.sstv.camera_source = false;
    s_media.sstv.progress = 0;
    s_media.sstv.decoder_status = SSTV_WAITING;
    copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "录音重解码中…");
    unlock_media();
    uint32_t processed = 0;
    while (!atomic_load(&s_media.sstv_stop)) {
        const size_t samples = fread(s_media.audio_buf, sizeof(int16_t), MIC_CHUNK_SAMPLES, file);
        if (samples == 0) break;
        sstv_decoder_feed(s_media.sstv_decoder, s_media.audio_buf, samples);
        processed += (uint32_t)(samples * sizeof(int16_t));
        lock_media();
        const sstv_status_t status = s_media.sstv_decoder->status;
        s_media.sstv.decoder_status = (int)status;
        s_media.sstv.progress = data_bytes
                                    ? (int)((uint64_t)processed * 100u / data_bytes)
                                    : 0;
        if (s_media.sstv.progress > 100) s_media.sstv.progress = 100;
        if (status == SSTV_COMPLETE) {
            s_media.sstv.progress = 100;
            s_media.sstv.has_image = true;
            s_media.sstv.camera_source = false;
            copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "录音重解码完成");
            complete = true;
            unlock_media();
            break;
        }
        snprintf(s_media.sstv.status, sizeof(s_media.sstv.status),
                 "录音重解码：%d%%", s_media.sstv.progress);
        unlock_media();
    }
    fclose(file);
    if (!complete) {
        lock_media();
        sstv_decoder_break(s_media.sstv_decoder);
        s_media.sstv.decoder_status = SSTV_INTERRUPTED;
        copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
                  atomic_load(&s_media.sstv_stop) ? "录音重解码已停止"
                                                  : "录音中未识别出 Robot36");
        unlock_media();
    }
done:
    lock_media();
    s_media.sstv.receiving = false;
    s_media.sstv.transmitting = false;
    s_media.sstv.recording = false;
    unlock_media();
    atomic_store(&s_media.sstv_task_running, false);
    s_media.sstv_task = NULL;
    vTaskDelete(NULL);
}

static void sstv_tx_task(void *arg)
{
    (void)arg;
    lock_media();
    const bool opened = open_output_locked(SSTV_AUDIO_RATE, 16, 1);
    if (opened) sstv_encoder_init(s_media.sstv_encoder, sstv_row_reader, &s_media);
    copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
              opened ? "正在发送 Robot36 帧头…" : "扬声器不可用");
    s_media.sstv.receiving = false;
    s_media.sstv.transmitting = opened;
    s_media.sstv.progress = 0;
    unlock_media();
    uint32_t sent = 0;
    while (opened && !atomic_load(&s_media.sstv_stop)) {
        const size_t count = sstv_encoder_read(s_media.sstv_encoder, s_media.audio_buf,
                                               AUDIO_CHUNK_SAMPLES);
        if (count == 0) break;
        lock_media();
        write_audio_locked(s_media.audio_buf, count);
        unlock_media();
        sent += (uint32_t)count;
        const int progress = (int)((uint64_t)sent * 100u / SSTV_TOTAL_SAMPLES);
        lock_media();
        s_media.sstv.progress = progress > 100 ? 100 : progress;
        if (sent < SSTV_TX_HEADER_SAMPLES)
            copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "正在发送 Robot36 VIS 帧头…");
        else if (progress < 100) {
            snprintf(s_media.sstv.status, sizeof(s_media.sstv.status),
                     "正在发送 Robot36：%d%%", s_media.sstv.progress);
        }
        unlock_media();
    }
    lock_media();
    close_output_locked();
    const bool stopped = atomic_load(&s_media.sstv_stop);
    s_media.sstv.transmitting = false;
    s_media.sstv.progress = stopped ? s_media.sstv.progress : 100;
    copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
              stopped ? "发射已停止" : "Robot36 发射完成");
    unlock_media();
    atomic_store(&s_media.sstv_task_running, false);
    s_media.sstv_task = NULL;
    vTaskDelete(NULL);
}

static uint16_t sstv_yuv_to_rgb565(int y, int u, int v)
{
    const int c = y - 16 < 0 ? 0 : y - 16;
    const int d = u - 128;
    const int e = v - 128;
    int r = (298 * c + 409 * e + 128) >> 8;
    int g = (298 * c - 100 * d - 208 * e + 128) >> 8;
    int b = (298 * c + 516 * d + 128) >> 8;
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static bool sstv_convert_camera_frame(const mosaico_camera_frame_t *frame, uint8_t *dst)
{
    if (!frame || !frame->data || !dst || frame->width == 0 || frame->height == 0) return false;
    const bool yuyv = frame->pixel_format == V4L2_PIX_FMT_YUYV;
    const bool uyvy = frame->pixel_format == V4L2_PIX_FMT_UYVY;
    if (!yuyv && !uyvy) return false;
    const uint32_t width = frame->width;
    const uint32_t height = frame->height;
    const uint32_t stride = frame->bytes_per_line ? frame->bytes_per_line : width * 2U;
    uint32_t crop_w = width, crop_h = height;
    if ((uint64_t)width * 3U > (uint64_t)height * 4U) {
        crop_w = height * 4U / 3U;
    } else if ((uint64_t)width * 3U < (uint64_t)height * 4U) {
        crop_h = width * 3U / 4U;
    }
    if (crop_w > width) crop_w = width;
    if (crop_h > height) crop_h = height;
    const uint32_t x0 = (width - crop_w) / 2U;
    const uint32_t y0 = (height - crop_h) / 2U;
    for (unsigned ty = 0; ty < SSTV_HEIGHT; ++ty) {
        const uint32_t sy = y0 + ty * crop_h / SSTV_HEIGHT;
        const uint8_t *row = (const uint8_t *)frame->data + (size_t)sy * stride;
        for (unsigned tx = 0; tx < SSTV_WIDTH; ++tx) {
            uint32_t sx = x0 + tx * crop_w / SSTV_WIDTH;
            if (sx >= width) sx = width - 1U;
            const uint32_t pair = sx & ~1U;
            const uint8_t *p = row + (size_t)pair * 2U;
            const uint8_t y0v = yuyv ? p[0] : p[1];
            const uint8_t u = yuyv ? p[1] : p[0];
            const uint8_t y1v = yuyv ? p[2] : p[3];
            const uint8_t v = yuyv ? p[3] : p[2];
            const uint16_t color = sstv_yuv_to_rgb565((sx & 1U) ? y1v : y0v, u, v);
            const size_t offset = ((size_t)ty * SSTV_WIDTH + tx) * 2U;
            dst[offset] = (uint8_t)(color & 0xffU);
            dst[offset + 1U] = (uint8_t)(color >> 8);
        }
    }
    return true;
}

static bool sstv_capture_camera(void)
{
    mosaico_camera_handle_t camera = NULL;
    mosaico_camera_config_t config = MOSAICO_CAMERA_DEFAULT_CONFIG();
    config.pixel_format = V4L2_PIX_FMT_UYVY;
    config.frame_timeout_ms = 1200;
    lock_media();
    copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "正在调用左侧摄像头…");
    unlock_media();
    esp_err_t err = mosaico_camera_new(&config, &camera);
    if (err != ESP_OK || !camera) {
        lock_media();
        s_media.sstv.camera_available = false;
        copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
                  "未检测到左侧摄像头模块");
        unlock_media();
        return false;
    }
    lock_media();
    s_media.sstv.camera_available = true;
    unlock_media();
    bool started = false;
    err = mosaico_camera_open(camera);
    if (err == ESP_OK) {
        err = mosaico_camera_start_stream(camera);
        started = err == ESP_OK;
    }
    mosaico_camera_frame_t frame = {0};
    for (int attempt = 0; err == ESP_OK && attempt < 3; ++attempt) {
        err = mosaico_camera_get_frame(camera, &frame);
        if (err == ESP_OK) break;
    }
    uint8_t *converted = NULL;
    bool ok = false;
    if (err == ESP_OK) {
        converted = heap_caps_malloc(SSTV_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!converted) converted = malloc(SSTV_BYTES);
        if (converted) ok = sstv_convert_camera_frame(&frame, converted);
        (void)mosaico_camera_return_frame(camera, &frame);
    }
    if (started) (void)mosaico_camera_stop_stream(camera);
    (void)mosaico_camera_close(camera);
    (void)mosaico_camera_del(camera);
    lock_media();
    if (ok && converted && s_media.sstv_camera_image) {
        memcpy(s_media.sstv_camera_image, converted, SSTV_BYTES);
        s_media.sstv.camera_ready = true;
        s_media.sstv.camera_source = true;
        copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
                  "摄像头画面已就绪，可发射 SSTV");
    } else {
        copy_text(s_media.sstv.status, sizeof(s_media.sstv.status),
                  "摄像头取图失败，请检查左侧模块");
    }
    unlock_media();
    free(converted);
    return ok;
}

static void media_sstv_start_rx(void)
{
    sstv_wait_stopped();
    stop_cw_task();
    radio_destroy_player();
    atomic_store(&s_media.sstv_stop, false);
    atomic_store(&s_media.sstv_task_running, true);
    if (xTaskCreate(sstv_rx_task, "sstv_rx", 8192, NULL, 5, &s_media.sstv_task) != pdPASS) {
        s_media.sstv_task = NULL;
        atomic_store(&s_media.sstv_task_running, false);
        sstv_set_status("SSTV 接收任务创建失败", false, false, 0);
    }
}

static void media_sstv_start_tx(void)
{
    sstv_wait_stopped();
    stop_cw_task();
    radio_destroy_player();
    atomic_store(&s_media.sstv_stop, false);
    atomic_store(&s_media.sstv_task_running, true);
    if (xTaskCreate(sstv_tx_task, "sstv_tx", 6144, NULL, 5, &s_media.sstv_task) != pdPASS) {
        s_media.sstv_task = NULL;
        atomic_store(&s_media.sstv_task_running, false);
        sstv_set_status("SSTV 发射任务创建失败", false, false, 0);
    }
}

static void media_sstv_start_replay(void)
{
    sstv_wait_stopped();
    stop_cw_task();
    radio_destroy_player();
    atomic_store(&s_media.sstv_stop, false);
    atomic_store(&s_media.sstv_task_running, true);
    if (xTaskCreate(sstv_replay_task, "sstv_replay", 8192, NULL, 4,
                    &s_media.sstv_task) != pdPASS) {
        s_media.sstv_task = NULL;
        atomic_store(&s_media.sstv_task_running, false);
        sstv_set_status("录音重解码任务创建失败", false, false, 0);
    }
}

static void media_sstv_stop(void)
{
    atomic_store(&s_media.sstv_stop, true);
}

void app_media_sstv_get(app_media_sstv_t *out)
{
    if (!out) return;
    lock_media();
    *out = s_media.sstv;
    unlock_media();
}

bool app_media_sstv_start_rx(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_SSTV_RX_TOGGLE);
    return cmd && post_command(cmd) == ESP_OK;
}

void app_media_sstv_stop_rx(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_SSTV_STOP);
    if (cmd) (void)post_command(cmd);
}

bool app_media_sstv_start_tx(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_SSTV_TX_START);
    return cmd && post_command(cmd) == ESP_OK;
}

void app_media_sstv_stop_tx(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_SSTV_STOP);
    if (cmd) (void)post_command(cmd);
}

const uint8_t *app_media_sstv_pixels(void)
{
    return s_media.sstv_decoder ? s_media.sstv_decoder->image : NULL;
}

const uint8_t *app_media_sstv_active_pixels(void)
{
    if (s_media.sstv.camera_source && s_media.sstv.camera_ready && s_media.sstv_camera_image) {
        return s_media.sstv_camera_image;
    }
    return s_media.sstv_decoder ? s_media.sstv_decoder->image : NULL;
}

bool app_media_sstv_camera_capture(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_SSTV_CAMERA_CAPTURE);
    return cmd && post_command(cmd) == ESP_OK;
}

bool app_media_sstv_replay(void)
{
    media_cmd_t *cmd = new_command(MEDIA_CMD_SSTV_REPLAY);
    return cmd && post_command(cmd) == ESP_OK;
}
