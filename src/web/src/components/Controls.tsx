import React from 'react';
import { IconCheck, IconClose } from './Icons';

interface SwitchProps {
  checked: boolean;
  onChange: (checked: boolean) => void;
  disabled?: boolean;
  label?: string;
}

export const M3Switch: React.FC<SwitchProps> = ({ checked, onChange, disabled, label }) => (
  <button
    type="button"
    role="switch"
    aria-checked={checked}
    aria-label={label}
    disabled={disabled}
    className={`m3-switch ${checked ? 'checked' : ''}`}
    onClick={(e) => {
      e.stopPropagation();
      onChange(!checked);
    }}
  >
    <span className="m3-switch-thumb">{checked ? <IconCheck size={12} /> : <IconClose size={11} />}</span>
  </button>
);

interface SliderProps {
  label: string;
  value: number;
  min: number;
  max: number;
  step: number;
  unit?: string;
  precision?: number;
  disabled?: boolean;
  valueText?: string;
  onChange: (value: number) => void;
}

export const M3Slider: React.FC<SliderProps> = ({
  label,
  value,
  min,
  max,
  step,
  unit = '',
  precision = 1,
  disabled = false,
  valueText,
  onChange
}) => {
  const pct = max > min ? Math.max(0, Math.min(100, ((value - min) / (max - min)) * 100)) : 0;
  const formatted = valueText ?? `${value.toFixed(precision)}${unit}`;

  return (
    <div className={`slider-field ${disabled ? 'disabled' : ''}`}>
      <div className="slider-header">
        <span className="slider-label">{label}</span>
        <span className="slider-value">{formatted}</span>
      </div>
      <input
        type="range"
        className="m3-range"
        min={min}
        max={max}
        step={step}
        value={value}
        disabled={disabled}
        style={{
          background: `linear-gradient(to right, var(--md-primary) ${pct}%, var(--md-surface-container-highest) ${pct}%)`
        }}
        onChange={(e) => onChange(parseFloat(e.target.value))}
      />
    </div>
  );
};
