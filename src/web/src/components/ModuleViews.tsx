import React, { useState } from 'react';
import {
  AppState,
  BUILTIN_GEQ_PRESETS,
  BassType,
  CurvePreview,
  DspConfig,
  GRAPHIC_EQ_FREQS,
  GraphicEqPresetId,
  ModuleId,
  REVERB_PRESETS
} from '../types';
import { M3Slider, M3Switch } from './Controls';
import { FrequencyGraph } from './FrequencyGraph';
import { IconChevronRight } from './Icons';
import { GeqPresetsModal, HeadphoneModelModal } from './Modals';

interface ModuleViewProps {
  moduleId: ModuleId;
  state: AppState;
  curve: CurvePreview | null;
  onPatchConfig: (partial: Partial<DspConfig>) => void;
  onStateUpdate: (next: AppState) => void;
}

export const ModuleDetailView: React.FC<ModuleViewProps> = ({
  moduleId,
  state,
  curve,
  onPatchConfig,
  onStateUpdate
}) => {
  const { config } = state;
  const [showHeadphoneModal, setShowHeadphoneModal] = useState(false);
  const [showPresetsModal, setShowPresetsModal] = useState(false);

  const freqs = curve?.frequencies ?? [];

  if (moduleId === 'autoEq') {
    const activeProfile = state.profiles.find((p) => p.id === state.device.activeProfileId);
    return (
      <>
        <div className="two-col-desktop">
          <div className="m3-card">
            <div className="m3-card-header">
              <div>
                <div className="m3-card-title">AutoEq</div>
                <div className="m3-card-subtitle">Minimum-phase FIR headphone compensation</div>
              </div>
              <M3Switch
                checked={config.autoEq.enabled}
                onChange={(enabled) => onPatchConfig({ autoEq: { ...config.autoEq, enabled } })}
              />
            </div>

            <button className="selector-tile" onClick={() => setShowHeadphoneModal(true)}>
              <div style={{ minWidth: 0 }}>
                <div className="selector-label">Headphone model</div>
                <div className="selector-value" style={{ overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap' }}>
                  {activeProfile ? activeProfile.name : 'Select or import profile...'}
                </div>
              </div>
              <IconChevronRight />
            </button>

            <M3Slider
              label="Strength"
              value={Math.round(config.autoEq.strength * 100)}
              min={0}
              max={100}
              step={1}
              unit="%"
              precision={0}
              onChange={(pct) => onPatchConfig({ autoEq: { ...config.autoEq, strength: pct / 100 } })}
            />
          </div>

          <div className="m3-card">
            <div className="m3-card-header">
              <div className="m3-card-title">Target compensation curve</div>
              <span style={{ fontSize: 12, color: 'var(--md-on-surface-variant)' }}>20 Hz – 20 kHz</span>
            </div>
            <FrequencyGraph
              frequencies={freqs}
              valuesDb={curve?.autoEqDb ?? []}
              yMin={-20}
              yMax={10}
              yTicks={[10, 5, 0, -5, -10, -15, -20]}
              height={235}
            />
          </div>
        </div>

        {showHeadphoneModal && (
          <HeadphoneModelModal
            state={state}
            onClose={() => setShowHeadphoneModal(false)}
            onStateUpdate={onStateUpdate}
          />
        )}
      </>
    );
  }

  if (moduleId === 'graphicEq') {
    const presetLabel =
      BUILTIN_GEQ_PRESETS.find((p) => p.id === config.graphicEq.preset)?.label ?? 'Custom';

    return (
      <>
        <div className="two-col-desktop">
          <div className="m3-card">
            <div className="m3-card-header">
              <div>
                <div className="m3-card-title">Graphic equalizer</div>
                <div className="m3-card-subtitle">9-band octave tone shaping</div>
              </div>
              <M3Switch
                checked={config.graphicEq.enabled}
                onChange={(enabled) => onPatchConfig({ graphicEq: { ...config.graphicEq, enabled } })}
              />
            </div>

            <button className="selector-tile" onClick={() => setShowPresetsModal(true)}>
              <div>
                <div className="selector-label">Presets</div>
                <div className="selector-value">{presetLabel}</div>
              </div>
              <IconChevronRight />
            </button>

            <div className="geq-deck">
              {GRAPHIC_EQ_FREQS.map((freq, idx) => {
                const val = config.graphicEq.bandsDb[idx] ?? 0;
                const pct = ((val + 7.5) / 15) * 100;
                return (
                  <div className="geq-band" key={freq}>
                    <span className="geq-db">{val > 0 ? `+${val.toFixed(1)}` : val.toFixed(1)}</span>
                    <div className="geq-slider-wrap">
                      <input
                        type="range"
                        className="geq-vertical-range"
                        min={-7.5}
                        max={7.5}
                        step={0.5}
                        value={val}
                        style={{
                          background: `linear-gradient(to right, var(--md-primary) ${pct}%, var(--md-surface-container-highest) ${pct}%)`
                        }}
                        onChange={(e) => {
                          const nextBands = [...config.graphicEq.bandsDb];
                          nextBands[idx] = parseFloat(e.target.value);
                          onPatchConfig({
                            graphicEq: {
                              ...config.graphicEq,
                              preset: 'custom',
                              bandsDb: nextBands
                            }
                          });
                        }}
                      />
                    </div>
                    <span className="geq-freq">{freq}</span>
                  </div>
                );
              })}
            </div>
          </div>

          <div className="m3-card">
            <div className="m3-card-header">
              <div className="m3-card-title">Frequency response</div>
              <span style={{ fontSize: 12, color: 'var(--md-on-surface-variant)' }}>±7.5 dB range</span>
            </div>
            <FrequencyGraph
              frequencies={freqs}
              valuesDb={curve?.graphicEqDb ?? []}
              yMin={-7.5}
              yMax={7.5}
              yTicks={[7.5, 5.0, 2.5, 0, -2.5, -5.0, -7.5]}
              height={250}
            />
          </div>
        </div>

        {showPresetsModal && (
          <GeqPresetsModal
            state={state}
            onClose={() => setShowPresetsModal(false)}
            onSelectBuiltin={(preset: GraphicEqPresetId) =>
              onPatchConfig({ graphicEq: { ...config.graphicEq, preset } })
            }
            onSelectCustom={(bandsDb) =>
              onPatchConfig({ graphicEq: { ...config.graphicEq, preset: 'custom', bandsDb } })
            }
            onStateUpdate={onStateUpdate}
          />
        )}
      </>
    );
  }

  if (moduleId === 'equalLoudness') {
    return (
      <div className="two-col-desktop">
        <div className="m3-card">
          <div className="m3-card-header">
            <div>
              <div className="m3-card-title">Equal loudness</div>
              <div className="m3-card-subtitle">ISO 226 volume-aware compensation</div>
            </div>
            <M3Switch
              checked={config.equalLoudness.enabled}
              onChange={(enabled) => onPatchConfig({ equalLoudness: { ...config.equalLoudness, enabled } })}
            />
          </div>

          <div
            style={{
              display: 'flex',
              justifyContent: 'space-between',
              padding: '12px 14px',
              borderRadius: 14,
              background: 'var(--md-surface-container-high)',
              fontSize: 13
            }}
          >
            <span style={{ color: 'var(--md-on-surface-variant)' }}>Current Windows volume</span>
            <strong style={{ fontVariantNumeric: 'tabular-nums' }}>
              {state.device.windowsVolumeDb.toFixed(1)} dB
            </strong>
          </div>

          <M3Slider
            label="Volume threshold"
            value={config.equalLoudness.volumeThresholdDb}
            min={-40}
            max={0}
            step={1}
            unit="dB"
            precision={0}
            onChange={(volumeThresholdDb) =>
              onPatchConfig({ equalLoudness: { ...config.equalLoudness, volumeThresholdDb } })
            }
          />

          <M3Slider
            label="Strength"
            value={Math.round(config.equalLoudness.strength * 100)}
            min={0}
            max={100}
            step={1}
            unit="%"
            precision={0}
            onChange={(pct) =>
              onPatchConfig({ equalLoudness: { ...config.equalLoudness, strength: pct / 100 } })
            }
          />
        </div>

        <div className="m3-card">
          <div className="m3-card-header">
            <div className="m3-card-title">ISO 226 compensation curve</div>
          </div>
          <FrequencyGraph
            frequencies={freqs}
            valuesDb={curve?.equalLoudnessDb ?? []}
            yMin={-25}
            yMax={5}
            yTicks={[5, 0, -5, -10, -15, -20, -25]}
            height={235}
          />
        </div>
      </div>
    );
  }

  if (moduleId === 'bassTuner') {
    const types: { id: BassType; label: string; desc: string }[] = [
      { id: 'natural', label: 'Natural', desc: 'Clean sub-bass boost or cut below cutoff' },
      { id: 'transient_compressor', label: 'Transient compressor', desc: 'Controls initial kick punch' },
      { id: 'sustain_compressor', label: 'Sustain compressor', desc: 'Levels sub-bass rumble while keeping punch' }
    ];

    return (
      <div className="two-col-desktop">
        <div className="m3-card">
          <div className="m3-card-header">
            <div>
              <div className="m3-card-title">Bass tuner</div>
              <div className="m3-card-subtitle">4th-order Linkwitz-Riley sub-bass processor</div>
            </div>
            <M3Switch
              checked={config.bassTuner.enabled}
              onChange={(enabled) => onPatchConfig({ bassTuner: { ...config.bassTuner, enabled } })}
            />
          </div>

          <M3Slider
            label="Cutoff frequency"
            value={config.bassTuner.cutoffHz}
            min={20}
            max={200}
            step={1}
            unit="Hz"
            precision={0}
            onChange={(cutoffHz) => onPatchConfig({ bassTuner: { ...config.bassTuner, cutoffHz } })}
          />

          <M3Slider
            label="Post-gain"
            value={config.bassTuner.postGainDb}
            min={-15}
            max={15}
            step={0.5}
            unit="dB"
            precision={1}
            onChange={(postGainDb) => onPatchConfig({ bassTuner: { ...config.bassTuner, postGainDb } })}
          />
        </div>

        <div className="m3-card">
          <div className="m3-card-title">Bass type</div>
          <div className="option-grid">
            {types.map((t) => (
              <button
                key={t.id}
                className={`option-chip ${config.bassTuner.type === t.id ? 'selected' : ''}`}
                onClick={() => onPatchConfig({ bassTuner: { ...config.bassTuner, type: t.id } })}
              >
                <div className="option-chip-title">{t.label}</div>
                <div className="option-chip-desc">{t.desc}</div>
              </button>
            ))}
          </div>
        </div>
      </div>
    );
  }

  if (moduleId === 'virtualizer') {
    return (
      <div className="m3-card" style={{ maxWidth: 640 }}>
        <div className="m3-card-header">
          <div>
            <div className="m3-card-title">Virtualizer</div>
            <div className="m3-card-subtitle">Mid/Side stereo soundstage widening</div>
          </div>
          <M3Switch
            checked={config.virtualizer.enabled}
            onChange={(enabled) => onPatchConfig({ virtualizer: { ...config.virtualizer, enabled } })}
          />
        </div>

        <M3Slider
          label="Strength"
          value={Math.round(config.virtualizer.strength * 100)}
          min={0}
          max={100}
          step={1}
          unit="%"
          precision={0}
          onChange={(pct) => onPatchConfig({ virtualizer: { ...config.virtualizer, strength: pct / 100 } })}
        />
      </div>
    );
  }

  if (moduleId === 'reverberation') {
    return (
      <div className="m3-card">
        <div className="m3-card-header">
          <div>
            <div className="m3-card-title">Reverberation</div>
            <div className="m3-card-subtitle">Acoustic room & hall simulation</div>
          </div>
          <M3Switch
            checked={config.reverberation.enabled}
            onChange={(enabled) => onPatchConfig({ reverberation: { ...config.reverberation, enabled } })}
          />
        </div>

        <div className="option-grid three-col">
          {REVERB_PRESETS.map((p) => (
            <button
              key={p.id}
              className={`option-chip ${config.reverberation.preset === p.id ? 'selected' : ''}`}
              onClick={() => onPatchConfig({ reverberation: { ...config.reverberation, preset: p.id } })}
            >
              <div className="option-chip-title">{p.label}</div>
              <div className="option-chip-desc">{p.desc}</div>
            </button>
          ))}
        </div>
      </div>
    );
  }

  if (moduleId === 'inputGain') {
    const displayedGain = config.inputGain.automatic
      ? state.telemetry.computedAutoInputGainDb
      : config.inputGain.manualGainDb;

    return (
      <div className="m3-card" style={{ maxWidth: 640 }}>
        <div className="m3-card-header">
          <div>
            <div className="m3-card-title">Input gain</div>
            <div className="m3-card-subtitle">Pre-stage digital headroom attenuation</div>
          </div>
          <M3Switch
            checked={config.inputGain.enabled}
            onChange={(enabled) => onPatchConfig({ inputGain: { ...config.inputGain, enabled } })}
          />
        </div>

        <div className="list-row" style={{ cursor: 'default' }}>
          <div style={{ flex: 1 }}>
            <div style={{ fontSize: 14, fontWeight: 500 }}>Automatic input gain</div>
            <div style={{ fontSize: 12, color: 'var(--md-on-surface-variant)' }}>
              Automatically prevents clipping from combined EQ boosts
            </div>
          </div>
          <M3Switch
            checked={config.inputGain.automatic}
            onChange={(automatic) => onPatchConfig({ inputGain: { ...config.inputGain, automatic } })}
          />
        </div>

        <M3Slider
          label="Input gain"
          value={displayedGain}
          min={-30}
          max={0}
          step={0.1}
          unit="dB"
          precision={1}
          disabled={config.inputGain.automatic}
          onChange={(manualGainDb) => onPatchConfig({ inputGain: { ...config.inputGain, manualGainDb } })}
        />
      </div>
    );
  }

  if (moduleId === 'limiter') {
    return (
      <div className="two-col-desktop">
        <div className="m3-card">
          <div className="m3-card-header">
            <div>
              <div className="m3-card-title">Limiter</div>
              <div className="m3-card-subtitle">Envelope dynamics & peak ceiling</div>
            </div>
            <M3Switch
              checked={config.limiter.enabled}
              onChange={(enabled) => onPatchConfig({ limiter: { ...config.limiter, enabled } })}
            />
          </div>

          <M3Slider
            label="Threshold"
            value={config.limiter.thresholdDb}
            min={-30}
            max={0}
            step={0.5}
            unit="dB"
            precision={1}
            onChange={(thresholdDb) => onPatchConfig({ limiter: { ...config.limiter, thresholdDb } })}
          />

          <M3Slider
            label="Ratio"
            value={config.limiter.ratio}
            min={1}
            max={20}
            step={0.5}
            valueText={`${config.limiter.ratio.toFixed(1)}:1`}
            onChange={(ratio) => onPatchConfig({ limiter: { ...config.limiter, ratio } })}
          />

          <M3Slider
            label="Post-gain"
            value={config.limiter.postGainDb}
            min={-12}
            max={12}
            step={0.5}
            unit="dB"
            precision={1}
            onChange={(postGainDb) => onPatchConfig({ limiter: { ...config.limiter, postGainDb } })}
          />
        </div>

        <div className="m3-card">
          <div className="m3-card-title">Timing</div>
          <M3Slider
            label="Attack time"
            value={config.limiter.attackMs}
            min={0.1}
            max={50}
            step={0.1}
            unit="ms"
            precision={1}
            onChange={(attackMs) => onPatchConfig({ limiter: { ...config.limiter, attackMs } })}
          />

          <M3Slider
            label="Release time"
            value={config.limiter.releaseMs}
            min={10}
            max={500}
            step={5}
            unit="ms"
            precision={0}
            onChange={(releaseMs) => onPatchConfig({ limiter: { ...config.limiter, releaseMs } })}
          />
        </div>
      </div>
    );
  }

  return (
    <div className="m3-card" style={{ maxWidth: 640 }}>
      <div className="m3-card-header">
        <div>
          <div className="m3-card-title">Channel balance</div>
          <div className="m3-card-subtitle">Independent left & right channel trims</div>
        </div>
        <M3Switch
          checked={config.channelBalance.enabled}
          onChange={(enabled) => onPatchConfig({ channelBalance: { ...config.channelBalance, enabled } })}
        />
      </div>

      <M3Slider
        label="Channel gain left"
        value={config.channelBalance.leftGainDb}
        min={-24}
        max={0}
        step={0.1}
        unit="dB"
        precision={1}
        onChange={(leftGainDb) => onPatchConfig({ channelBalance: { ...config.channelBalance, leftGainDb } })}
      />

      <M3Slider
        label="Channel gain right"
        value={config.channelBalance.rightGainDb}
        min={-24}
        max={0}
        step={0.1}
        unit="dB"
        precision={1}
        onChange={(rightGainDb) => onPatchConfig({ channelBalance: { ...config.channelBalance, rightGainDb } })}
      />
    </div>
  );
};
