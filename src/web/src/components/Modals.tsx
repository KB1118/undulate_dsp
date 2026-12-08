import React, { useEffect, useRef, useState } from 'react';
import { api } from '../api';
import {
  AppSettings,
  AppState,
  AutoEqSearchEntry,
  BUILTIN_GEQ_PRESETS,
  GraphicEqPresetId
} from '../types';
import { M3Switch } from './Controls';
import { IconClose, IconMoon, IconSearch, IconSun, IconUpload } from './Icons';

interface HeadphoneModalProps {
  state: AppState;
  onClose: () => void;
  onStateUpdate: (next: AppState) => void;
}

export const HeadphoneModelModal: React.FC<HeadphoneModalProps> = ({ state, onClose, onStateUpdate }) => {
  const [tab, setTab] = useState<'saved' | 'catalog'>('saved');
  const [query, setQuery] = useState('');
  const [results, setResults] = useState<AutoEqSearchEntry[]>([]);
  const [totalIndexed, setTotalIndexed] = useState(0);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [dragging, setDragging] = useState(false);
  const fileInputRef = useRef<HTMLInputElement>(null);

  useEffect(() => {
    let active = true;
    const timer = setTimeout(async () => {
      try {
        const res = await api.searchAutoEq(query, 40);
        if (active) {
          setResults(res.results);
          setTotalIndexed(res.totalIndexed);
        }
      } catch {
        // ignore transient search errors
      }
    }, 120);
    return () => {
      active = false;
      clearTimeout(timer);
    };
  }, [query]);

  const handleImportFiles = async (files: FileList | null) => {
    if (!files || files.length === 0) return;
    setError(null);
    setBusy(true);
    try {
      const file = files[0];
      const text = await file.text();
      const next = await api.importProfile(file.name, text);
      onStateUpdate(next);
      setTab('saved');
    } catch (err) {
      setError((err as Error).message);
    } finally {
      setBusy(false);
    }
  };

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div className="modal-dialog" onClick={(e) => e.stopPropagation()}>
        <div className="modal-header">
          <div className="modal-title">Headphone model</div>
          <button className="icon-btn" onClick={onClose} aria-label="Close">
            <IconClose size={16} />
          </button>
        </div>

        <div className="modal-body">
          <div className="tab-strip">
            <button className={`tab-btn ${tab === 'saved' ? 'active' : ''}`} onClick={() => setTab('saved')}>
              Saved & Imported ({state.profiles.length})
            </button>
            <button className={`tab-btn ${tab === 'catalog' ? 'active' : ''}`} onClick={() => setTab('catalog')}>
              AutoEq Search ({totalIndexed || '6,290'})
            </button>
          </div>

          {error && <div className="banner-error">{error}</div>}

          {tab === 'saved' ? (
            <>
              <div
                className={`dropzone ${dragging ? 'dragging' : ''}`}
                onDragOver={(e) => {
                  e.preventDefault();
                  setDragging(true);
                }}
                onDragLeave={() => setDragging(false)}
                onDrop={(e) => {
                  e.preventDefault();
                  setDragging(false);
                  void handleImportFiles(e.dataTransfer.files);
                }}
              >
                <div style={{ marginBottom: 8 }}>Drop a <strong>squig.link</strong> or <strong>AutoEq</strong> <code>GraphicEQ</code> <code>.txt</code> file here</div>
                <input
                  ref={fileInputRef}
                  type="file"
                  accept=".txt"
                  style={{ display: 'none' }}
                  onChange={(e) => void handleImportFiles(e.target.files)}
                />
                <button className="m3-btn tonal" disabled={busy} onClick={() => fileInputRef.current?.click()}>
                  <IconUpload size={15} />
                  Import .txt file
                </button>
              </div>

              {state.profiles.length === 0 ? (
                <div style={{ fontSize: 13, color: 'var(--md-on-surface-variant)', textAlign: 'center', padding: '14px 8px' }}>
                  No saved profiles yet. Import a <code>.txt</code> file above or switch to <strong>AutoEq Search</strong>.
                </div>
              ) : (
                state.profiles.map((p) => {
                  const selected = p.id === state.device.activeProfileId;
                  return (
                    <div
                      key={p.id}
                      className={`list-row ${selected ? 'selected' : ''}`}
                      onClick={async () => {
                        setBusy(true);
                        try {
                          onStateUpdate(await api.selectProfile(p.id));
                          onClose();
                        } finally {
                          setBusy(false);
                        }
                      }}
                    >
                      <input type="radio" checked={selected} readOnly />
                      <div style={{ flex: 1, minWidth: 0 }}>
                        <div style={{ fontSize: 13.5, fontWeight: 500, overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap' }}>
                          {p.name}
                        </div>
                        <div style={{ fontSize: 11, opacity: 0.75 }}>{p.source}</div>
                      </div>
                      <button
                        className="icon-btn"
                        title="Remove profile"
                        onClick={async (e) => {
                          e.stopPropagation();
                          onStateUpdate(await api.deleteProfile(p.id));
                        }}
                      >
                        <IconClose size={14} />
                      </button>
                    </div>
                  );
                })
              )}
            </>
          ) : (
            <>
              <div style={{ position: 'relative' }}>
                <span style={{ position: 'absolute', left: 12, top: 11, color: 'var(--md-on-surface-variant)' }}>
                  <IconSearch size={17} />
                </span>
                <input
                  className="text-input"
                  style={{ paddingLeft: 38 }}
                  placeholder="Search e.g. Sennheiser HD 650, AirPods, Moondrop..."
                  value={query}
                  autoFocus
                  onChange={(e) => setQuery(e.target.value)}
                />
              </div>

              {results.map((item) => (
                <div
                  key={item.id}
                  className="list-row"
                  onClick={async () => {
                    setError(null);
                    setBusy(true);
                    try {
                      onStateUpdate(await api.selectAutoEq(item.id));
                      onClose();
                    } catch (err) {
                      setError((err as Error).message);
                    } finally {
                      setBusy(false);
                    }
                  }}
                >
                  <div style={{ flex: 1, minWidth: 0 }}>
                    <div style={{ fontSize: 13.5, fontWeight: 500 }}>{item.name}</div>
                    <div style={{ fontSize: 11.5, color: 'var(--md-on-surface-variant)' }}>{item.source}</div>
                  </div>
                  <span
                    style={{
                      fontSize: 10.5,
                      fontWeight: 600,
                      padding: '3px 8px',
                      borderRadius: 999,
                      background: item.bundled ? 'var(--md-primary-container)' : 'var(--md-surface-container)',
                      color: item.bundled ? 'var(--md-on-primary-container)' : 'var(--md-on-surface-variant)'
                    }}
                  >
                    {item.bundled ? 'Offline' : 'Fetch'}
                  </span>
                </div>
              ))}
            </>
          )}
        </div>

        <div className="modal-footer">
          {state.device.activeProfileId && (
            <button
              className="m3-btn text"
              onClick={async () => {
                onStateUpdate(await api.selectProfile(''));
                onClose();
              }}
            >
              Clear selection
            </button>
          )}
          <button className="m3-btn filled" onClick={onClose}>
            Done
          </button>
        </div>
      </div>
    </div>
  );
};

interface GeqPresetsModalProps {
  state: AppState;
  onClose: () => void;
  onSelectBuiltin: (preset: GraphicEqPresetId) => void;
  onSelectCustom: (bandsDb: number[]) => void;
  onStateUpdate: (next: AppState) => void;
}

export const GeqPresetsModal: React.FC<GeqPresetsModalProps> = ({
  state,
  onClose,
  onSelectBuiltin,
  onSelectCustom,
  onStateUpdate
}) => {
  const [creating, setCreating] = useState(false);
  const [newName, setNewName] = useState('');

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div className="modal-dialog" onClick={(e) => e.stopPropagation()}>
        <div className="modal-header">
          <div className="modal-title">Presets</div>
          <button className="icon-btn" onClick={onClose}>
            <IconClose size={16} />
          </button>
        </div>

        <div className="modal-body">
          {BUILTIN_GEQ_PRESETS.map((p) => {
            const selected = state.config.graphicEq.preset === p.id;
            return (
              <div
                key={p.id}
                className={`list-row ${selected ? 'selected' : ''}`}
                onClick={() => {
                  onSelectBuiltin(p.id);
                  onClose();
                }}
              >
                <input type="radio" checked={selected} readOnly />
                <span style={{ fontSize: 14, fontWeight: 500 }}>{p.label}</span>
              </div>
            );
          })}

          {state.customGeqPresets.length > 0 && (
            <div className="section-label" style={{ marginTop: 8 }}>Custom presets</div>
          )}

          {state.customGeqPresets.map((cp) => (
            <div
              key={cp.name}
              className="list-row"
              onClick={() => {
                onSelectCustom(cp.bandsDb);
                onClose();
              }}
            >
              <span style={{ flex: 1, fontSize: 14, fontWeight: 500 }}>{cp.name}</span>
              <button
                className="icon-btn"
                onClick={async (e) => {
                  e.stopPropagation();
                  onStateUpdate(await api.deleteGeqPreset(cp.name));
                }}
              >
                <IconClose size={14} />
              </button>
            </div>
          ))}

          {creating && (
            <div style={{ display: 'flex', gap: 8, marginTop: 4 }}>
              <input
                className="text-input"
                placeholder="Preset name"
                value={newName}
                autoFocus
                onChange={(e) => setNewName(e.target.value)}
              />
              <button
                className="m3-btn filled"
                onClick={async () => {
                  if (!newName.trim()) return;
                  onStateUpdate(await api.saveGeqPreset(newName.trim(), state.config.graphicEq.bandsDb));
                  setNewName('');
                  setCreating(false);
                }}
              >
                Save
              </button>
            </div>
          )}
        </div>

        <div className="modal-footer">
          <button className="m3-btn tonal" onClick={() => setCreating((v) => !v)}>
            {creating ? 'Cancel new' : 'New preset'}
          </button>
          <button className="m3-btn text" onClick={onClose}>
            Close
          </button>
        </div>
      </div>
    </div>
  );
};

interface SettingsModalProps {
  state: AppState;
  onClose: () => void;
  onUpdateSettings: (partial: Partial<AppSettings>) => Promise<void>;
}

export const SettingsModal: React.FC<SettingsModalProps> = ({ state, onClose, onUpdateSettings }) => {
  const { settings, telemetry } = state;

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div className="modal-dialog" onClick={(e) => e.stopPropagation()}>
        <div className="modal-header">
          <div className="modal-title">Settings</div>
          <button className="icon-btn" onClick={onClose}>
            <IconClose size={16} />
          </button>
        </div>

        <div className="modal-body">
          <div className="section-label" style={{ marginTop: 0 }}>Appearance</div>
          <div className="option-grid two-col">
            <button
              className={`option-chip ${settings.themeMode === 'dark' ? 'selected' : ''}`}
              onClick={() => void onUpdateSettings({ themeMode: 'dark' })}
            >
              <div style={{ display: 'flex', alignItems: 'center', gap: 8 }}>
                <IconMoon size={16} />
                <span className="option-chip-title">Dark mode</span>
              </div>
            </button>
            <button
              className={`option-chip ${settings.themeMode === 'light' ? 'selected' : ''}`}
              onClick={() => void onUpdateSettings({ themeMode: 'light' })}
            >
              <div style={{ display: 'flex', alignItems: 'center', gap: 8 }}>
                <IconSun size={16} />
                <span className="option-chip-title">Light mode</span>
              </div>
            </button>
          </div>

          <div className="section-label">Windows & Tray</div>
          <div className="list-row" style={{ cursor: 'default' }}>
            <div style={{ flex: 1 }}>
              <div style={{ fontSize: 14, fontWeight: 500 }}>Launch at startup</div>
              <div style={{ fontSize: 11.5, color: 'var(--md-on-surface-variant)' }}>Start quietly in system tray on login</div>
            </div>
            <M3Switch
              checked={settings.launchAtStartup}
              onChange={(v) => void onUpdateSettings({ launchAtStartup: v })}
            />
          </div>

          <div className="list-row" style={{ cursor: 'default' }}>
            <div style={{ flex: 1 }}>
              <div style={{ fontSize: 14, fontWeight: 500 }}>Per-device auto-switching</div>
              <div style={{ fontSize: 11.5, color: 'var(--md-on-surface-variant)' }}>Remember EQ & effects separately per output device</div>
            </div>
            <M3Switch
              checked={settings.autoSwitchPerDevice}
              onChange={(v) => void onUpdateSettings({ autoSwitchPerDevice: v })}
            />
          </div>

          <div className="section-label">Open Web UI Mode</div>
          <div className="option-grid two-col">
            <button
              className={`option-chip ${settings.openMode === 'browser' ? 'selected' : ''}`}
              onClick={() => void onUpdateSettings({ openMode: 'browser' })}
            >
              <div className="option-chip-title">Default browser</div>
              <div className="option-chip-desc">Opens in your web browser</div>
            </button>
            <button
              className={`option-chip ${settings.openMode === 'app_window' ? 'selected' : ''}`}
              onClick={() => void onUpdateSettings({ openMode: 'app_window' })}
            >
              <div className="option-chip-title">App window</div>
              <div className="option-chip-desc">Compact standalone window</div>
            </button>
          </div>

          <div className="section-label">DSP Buffer Size</div>
          <div className="option-grid two-col">
            {[512, 1024, 2048, 4096].map((sz) => (
              <button
                key={sz}
                className={`option-chip ${settings.bufferSize === sz ? 'selected' : ''}`}
                onClick={() => void onUpdateSettings({ bufferSize: sz })}
              >
                <div className="option-chip-title">{sz} samples</div>
                <div className="option-chip-desc">{sz <= 512 ? 'Lowest latency' : sz >= 2048 ? 'Highest bass precision' : 'Balanced'}</div>
              </button>
            ))}
          </div>

          <div className="section-label">Audio Engine Telemetry</div>
          <div className="telemetry-grid">
            <div className="telemetry-tile">
              <div className="telemetry-k">Sample rate</div>
              <div className="telemetry-v">{telemetry.sampleRate} Hz</div>
            </div>
            <div className="telemetry-tile">
              <div className="telemetry-k">Auto input headroom</div>
              <div className="telemetry-v">{telemetry.computedAutoInputGainDb.toFixed(1)} dB</div>
            </div>
            <div className="telemetry-tile">
              <div className="telemetry-k">Input / Output peak</div>
              <div className="telemetry-v">
                {telemetry.inputPeakDb <= -119 ? '-∞' : telemetry.inputPeakDb.toFixed(1)} /{' '}
                {telemetry.outputPeakDb <= -119 ? '-∞' : telemetry.outputPeakDb.toFixed(1)} dB
              </div>
            </div>
            <div className="telemetry-tile">
              <div className="telemetry-k">Limiter reduction</div>
              <div className="telemetry-v">{telemetry.limiterGainReductionDb.toFixed(1)} dB</div>
            </div>
          </div>
        </div>

        <div className="modal-footer">
          <button className="m3-btn filled" onClick={onClose}>
            Done
          </button>
        </div>
      </div>
    </div>
  );
};

export const HelpModal: React.FC<{ onClose: () => void }> = ({ onClose }) => (
  <div className="modal-backdrop" onClick={onClose}>
    <div className="modal-dialog" onClick={(e) => e.stopPropagation()}>
      <div className="modal-header">
        <div className="modal-title">Undulate Quick Guide</div>
        <button className="icon-btn" onClick={onClose}>
          <IconClose size={16} />
        </button>
      </div>
      <div className="modal-body" style={{ fontSize: 13.5, lineHeight: 1.55, color: 'var(--md-on-surface-variant)' }}>
        <p>
          <strong style={{ color: 'var(--md-on-surface)' }}>AutoEq & squig.link Import:</strong> Open{' '}
          <strong>AutoEq</strong> → <strong>Headphone model</strong> to search 6,290+ AutoEq headphone profiles or drop a{' '}
          <code>GraphicEQ: ...</code> <code>.txt</code> file exported from <strong>squig.link</strong> or{' '}
          <strong>autoeq.app</strong>.
        </p>
        <p>
          <strong style={{ color: 'var(--md-on-surface)' }}>Automatic Input Gain:</strong> Keep{' '}
          <strong>Input gain</strong> enabled on Automatic so Undulate computes the exact negative preamp needed to prevent clipping when stacking AutoEq, Graphic EQ, and Bass Tuner.
        </p>
        <p>
          <strong style={{ color: 'var(--md-on-surface)' }}>Per-Device Profiles:</strong> Undulate remembers separate settings for your headphones, USB DAC, Bluetooth headset, and speakers automatically.
        </p>
        <p>
          <strong style={{ color: 'var(--md-on-surface)' }}>System Tray Menu:</strong> Click the Undulate tray icon to toggle processing, hover over <strong>Switch EQ Profile</strong> or <strong>Quick Toggles</strong>, or toggle <strong>Launch at startup</strong>.
        </p>
      </div>
      <div className="modal-footer">
        <button className="m3-btn filled" onClick={onClose}>
          Got it
        </button>
      </div>
    </div>
  </div>
);
