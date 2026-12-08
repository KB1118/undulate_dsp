export type ThemeMode = 'dark' | 'light';
export type OpenMode = 'browser' | 'app_window';

export type GraphicEqPresetId =
  | 'flat'
  | 'dark'
  | 'bright'
  | 'bass_boost'
  | 'bass_reduction'
  | 'treble_boost'
  | 'treble_reduction'
  | 'vocal_boost'
  | 'm_shaped'
  | 'u_shaped'
  | 'v_shaped'
  | 'w_shaped'
  | 'custom';

export type BassType = 'natural' | 'transient_compressor' | 'sustain_compressor';

export type ReverbPresetId =
  | 'small_room'
  | 'medium_room'
  | 'large_room'
  | 'medium_hall'
  | 'large_hall'
  | 'plate';

export interface DspConfig {
  masterEnabled: boolean;
  bufferSize: number;
  autoEq: {
    enabled: boolean;
    strength: number;
  };
  graphicEq: {
    enabled: boolean;
    preset: GraphicEqPresetId;
    bandsDb: number[];
  };
  equalLoudness: {
    enabled: boolean;
    volumeThresholdDb: number;
    currentVolumeDb: number;
    strength: number;
  };
  bassTuner: {
    enabled: boolean;
    type: BassType;
    cutoffHz: number;
    postGainDb: number;
  };
  virtualizer: {
    enabled: boolean;
    strength: number;
  };
  reverberation: {
    enabled: boolean;
    preset: ReverbPresetId;
  };
  inputGain: {
    enabled: boolean;
    automatic: boolean;
    manualGainDb: number;
  };
  limiter: {
    enabled: boolean;
    attackMs: number;
    releaseMs: number;
    ratio: number;
    thresholdDb: number;
    postGainDb: number;
  };
  channelBalance: {
    enabled: boolean;
    leftGainDb: number;
    rightGainDb: number;
  };
}

export interface DeviceInfo {
  id: string;
  name: string;
  activeProfileId: string;
  windowsVolumeDb: number;
}

export interface AudioEndpointItem {
  id: string;
  name: string;
  isDefault: boolean;
  isHooked: boolean;
  volumeDb: number;
}

export interface AppSettings {
  launchAtStartup: boolean;
  themeMode: ThemeMode;
  openMode: OpenMode;
  port: number;
  autoSwitchPerDevice: boolean;
  bufferSize: number;
}

export interface EqProfileSummary {
  id: string;
  name: string;
  source: string;
}

export interface CustomGeqPreset {
  name: string;
  bandsDb: number[];
}

export interface DspTelemetry {
  computedAutoInputGainDb: number;
  inputPeakDb: number;
  outputPeakDb: number;
  limiterGainReductionDb: number;
  sampleRate: number;
  processedFrames: number;
  apoActive: boolean;
}

export interface AppState {
  device: DeviceInfo;
  config: DspConfig;
  settings: AppSettings;
  profiles: EqProfileSummary[];
  customGeqPresets: CustomGeqPreset[];
  telemetry: DspTelemetry;
}

export interface CurvePreview {
  frequencies: number[];
  autoEqDb: number[];
  graphicEqDb: number[];
  equalLoudnessDb: number[];
  combinedDb: number[];
}

export interface AutoEqSearchEntry {
  id: string;
  name: string;
  source: string;
  bundled: boolean;
}

export type ModuleId =
  | 'autoEq'
  | 'graphicEq'
  | 'equalLoudness'
  | 'bassTuner'
  | 'virtualizer'
  | 'reverberation'
  | 'inputGain'
  | 'limiter'
  | 'channelBalance';

export const GRAPHIC_EQ_FREQS = ['63', '125', '250', '500', '1k', '2k', '4k', '8k', '16k'];

export const BUILTIN_GEQ_PRESETS: { id: GraphicEqPresetId; label: string }[] = [
  { id: 'flat', label: 'Flat' },
  { id: 'dark', label: 'Dark' },
  { id: 'bright', label: 'Bright' },
  { id: 'bass_boost', label: 'Bass boost' },
  { id: 'bass_reduction', label: 'Bass reduction' },
  { id: 'treble_boost', label: 'Treble boost' },
  { id: 'treble_reduction', label: 'Treble reduction' },
  { id: 'vocal_boost', label: 'Vocal boost' },
  { id: 'm_shaped', label: 'M-shaped' },
  { id: 'u_shaped', label: 'U-shaped' },
  { id: 'v_shaped', label: 'V-shaped' },
  { id: 'w_shaped', label: 'W-shaped' }
];

export const REVERB_PRESETS: { id: ReverbPresetId; label: string; desc: string }[] = [
  { id: 'small_room', label: 'Small room', desc: 'Intimate early reflections' },
  { id: 'medium_room', label: 'Medium room', desc: 'Balanced studio ambience' },
  { id: 'large_room', label: 'Large room', desc: 'Open natural decay' },
  { id: 'medium_hall', label: 'Medium hall', desc: 'Warm concert stage' },
  { id: 'large_hall', label: 'Large hall', desc: 'Expansive reverberant tail' },
  { id: 'plate', label: 'Plate', desc: 'Bright metallic studio plate' }
];
