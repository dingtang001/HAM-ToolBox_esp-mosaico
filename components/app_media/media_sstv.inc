/* Included by app_media.c: Robot36 receive/transmit over the ES8311 codec. */
#define SSTV_AUDIO_RATE 8000
#define SSTV_TOTAL_SAMPLES (SSTV_TX_HEADER_SAMPLES + 240u * SSTV_TX_LINE_SAMPLES + 800u)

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
    while (opened && !atomic_load(&s_media.sstv_stop)) {
        int got;
        lock_media();
        got = esp_codec_dev_read(s_media.microphone, s_media.audio_buf,
                                 MIC_CHUNK_SAMPLES * sizeof(int16_t));
        sstv_decoder_feed(s_media.sstv_decoder, s_media.audio_buf, MIC_CHUNK_SAMPLES);
        const sstv_status_t status = s_media.sstv_decoder->status;
        s_media.sstv.decoder_status = (int)status;
        s_media.sstv.has_image = status == SSTV_COMPLETE;
        if (status == SSTV_WAITING) {
            copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "等待 Robot36 VIS 信号…");
            s_media.sstv.progress = 0;
        } else if (status == SSTV_RECEIVING) {
            const unsigned lines = s_media.sstv_decoder->lines;
            s_media.sstv.progress = lines > 240 ? 99 : (int)(lines * 100 / 240);
            snprintf(s_media.sstv.status, sizeof(s_media.sstv.status),
                     "正在接收 Robot36：%u / 240 行", lines > 240 ? 240u : lines);
        } else if (status == SSTV_COMPLETE) {
            s_media.sstv.progress = 100;
            s_media.sstv.receiving = false;
            s_media.sstv.has_image = true;
            copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "Robot36 接收完成");
        }
        unlock_media();
        if (got <= 0) vTaskDelay(pdMS_TO_TICKS(10));
        if (s_media.sstv.decoder_status == SSTV_COMPLETE) break;
    }
    lock_media();
    close_input_locked();
    const bool complete = s_media.sstv.decoder_status == SSTV_COMPLETE;
    if (!complete) {
        sstv_decoder_break(s_media.sstv_decoder);
        s_media.sstv.decoder_status = SSTV_INTERRUPTED;
        copy_text(s_media.sstv.status, sizeof(s_media.sstv.status), "接收已停止");
    }
    s_media.sstv.receiving = false;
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
