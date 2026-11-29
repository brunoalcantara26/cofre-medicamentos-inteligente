-- schema.sql - banco SQLite do Cofre de Medicamentos Inteligente

-- Leituras periódicas (uma linha a cada 5 s, enviada pelo ESP32)
CREATE TABLE IF NOT EXISTS leituras (
  id               INTEGER PRIMARY KEY AUTOINCREMENT,
  ts               TEXT    NOT NULL DEFAULT (datetime('now','localtime')), -- data/hora do registro
  temperatura      REAL,     -- temperatura interna em graus Celsius (NTC)
  luz              REAL,     -- luz dentro da caixa, 0 a 100 %
  tampa_aberta     INTEGER,  -- 1 = aberta, 0 = fechada
  estado           TEXT,     -- NORMAL | DOSE_PENDENTE | ALERTA_AMBIENTE
  dose_pendente    INTEGER,  -- 1 = dose aguardando o botão "Tomei"
  minutos_pendente INTEGER,  -- minutos desde que a dose ficou pendente
  alerta_ambiente  INTEGER,  -- 1 = temperatura fora da faixa ou tampa aberta por muito tempo
  silenciado       INTEGER   -- 1 = buzzer do alerta ambiente silenciado
);

-- Eventos pontuais (uma linha por acontecimento)
CREATE TABLE IF NOT EXISTS eventos (
  id         INTEGER PRIMARY KEY AUTOINCREMENT,
  ts         TEXT    NOT NULL DEFAULT (datetime('now','localtime')),
  evento     TEXT    NOT NULL, -- dose_pendente | dose_confirmada | tampa_aberta | tampa_fechada |
                               -- alerta_temperatura | alerta_tampa | alerta_ambiente_normalizado
  atraso_min INTEGER           -- só em dose_confirmada: minutos entre o horário e o "Tomei"
);

CREATE INDEX IF NOT EXISTS idx_leituras_ts ON leituras(ts);
CREATE INDEX IF NOT EXISTS idx_eventos_ts  ON eventos(ts);
