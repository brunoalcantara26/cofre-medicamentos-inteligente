-- consultas.sql - consultas úteis para o problema (idoso + cuidador)

-- 1) Doses confirmadas por dia
SELECT date(ts) AS dia, COUNT(*) AS doses_confirmadas
FROM eventos
WHERE evento = 'dose_confirmada'
GROUP BY date(ts)
ORDER BY dia DESC;

-- 2) Atraso médio e maior atraso para tomar a dose
SELECT COUNT(*)                  AS doses,
       ROUND(AVG(atraso_min), 1) AS atraso_medio_min,
       MAX(atraso_min)           AS maior_atraso_min
FROM eventos
WHERE evento = 'dose_confirmada';

-- 3) Picos de temperatura por dia
SELECT date(ts)                  AS dia,
       MAX(temperatura)          AS temp_max,
       MIN(temperatura)          AS temp_min,
       ROUND(AVG(temperatura),1) AS temp_media
FROM leituras
GROUP BY date(ts)
ORDER BY dia DESC;

-- 4) Alertas ambientais por dia e tipo (temperatura x tampa aberta)
SELECT date(ts) AS dia, evento, COUNT(*) AS ocorrencias
FROM eventos
WHERE evento IN ('alerta_temperatura', 'alerta_tampa')
GROUP BY date(ts), evento
ORDER BY dia DESC;
