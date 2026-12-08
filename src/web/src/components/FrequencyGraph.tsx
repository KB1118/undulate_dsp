import React, { useId } from 'react';

interface FrequencyGraphProps {
  frequencies: number[];
  valuesDb: number[];
  yMin: number;
  yMax: number;
  yTicks: number[];
  height?: number;
  onClick?: () => void;
  hint?: string;
}

const LOG_X_TICKS = [54, 148, 403, 1096, 2980, 8103];

export const FrequencyGraph: React.FC<FrequencyGraphProps> = ({
  frequencies,
  valuesDb,
  yMin,
  yMax,
  yTicks,
  height = 210,
  onClick,
  hint
}) => {
  const gradId = useId();
  const width = 420;
  const padL = 34;
  const padR = 12;
  const padT = 14;
  const padB = 26;
  const plotW = width - padL - padR;
  const plotH = height - padT - padB;

  const logMin = Math.log10(20);
  const logMax = Math.log10(20000);

  const mapX = (freq: number) => {
    const f = Math.max(20, Math.min(20000, freq));
    return padL + ((Math.log10(f) - logMin) / (logMax - logMin)) * plotW;
  };

  const mapY = (db: number) => {
    const clamped = Math.max(yMin, Math.min(yMax, db));
    const norm = (clamped - yMin) / Math.max(yMax - yMin, 1e-6);
    return padT + (1 - norm) * plotH;
  };

  let linePath = '';
  let areaPath = '';
  if (frequencies.length > 1 && frequencies.length === valuesDb.length) {
    const pts = frequencies.map((f, i) => ({ x: mapX(f), y: mapY(valuesDb[i]) }));
    linePath = pts.map((p, i) => `${i === 0 ? 'M' : 'L'} ${p.x.toFixed(1)} ${p.y.toFixed(1)}`).join(' ');
    const bottomY = padT + plotH;
    areaPath = `${linePath} L ${pts[pts.length - 1].x.toFixed(1)} ${bottomY} L ${pts[0].x.toFixed(1)} ${bottomY} Z`;
  }

  return (
    <div
      onClick={onClick}
      style={{
        background: 'var(--md-surface-container-high)',
        borderRadius: 18,
        border: '1px solid var(--md-outline-variant)',
        padding: '8px 6px 4px',
        cursor: onClick ? 'pointer' : 'default'
      }}
      title={hint}
    >
      <svg viewBox={`0 0 ${width} ${height}`} width="100%" style={{ display: 'block' }}>
        <defs>
          <linearGradient id={gradId} x1="0" y1="0" x2="0" y2="1">
            <stop offset="0%" stopColor="var(--md-graph-stroke)" stopOpacity="0.34" />
            <stop offset="100%" stopColor="var(--md-graph-stroke)" stopOpacity="0.02" />
          </linearGradient>
        </defs>

        {yTicks.map((tick) => {
          const y = mapY(tick);
          const isZero = Math.abs(tick) < 0.01;
          return (
            <g key={tick}>
              <line
                x1={padL}
                x2={width - padR}
                y1={y}
                y2={y}
                stroke={isZero ? 'var(--md-graph-zero)' : 'var(--md-graph-grid)'}
                strokeWidth={isZero ? 1.2 : 1}
              />
              <text
                x={padL - 6}
                y={y + 3.5}
                textAnchor="end"
                fontSize="10"
                fill="var(--md-on-surface-variant)"
              >
                {tick}
              </text>
            </g>
          );
        })}

        {LOG_X_TICKS.map((hz) => {
          const x = mapX(hz);
          return (
            <text
              key={hz}
              x={x}
              y={height - 6}
              textAnchor="middle"
              fontSize="10"
              fill="var(--md-on-surface-variant)"
            >
              {hz}
            </text>
          );
        })}

        {areaPath && <path d={areaPath} fill={`url(#${gradId})`} />}
        {linePath && (
          <path
            d={linePath}
            fill="none"
            stroke="var(--md-graph-stroke)"
            strokeWidth="2.5"
            strokeLinejoin="round"
            strokeLinecap="round"
          />
        )}
      </svg>
    </div>
  );
};
