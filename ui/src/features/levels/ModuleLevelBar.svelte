<script lang="ts">
  import { cn } from '../../lib/components/classNames';
  import { formatTrimDb, MAX_TRIM_DB, MIN_TRIM_DB } from '../../lib/engine/autoLevel';

  /**
   * One module's level: what it puts out (a peak meter, after its trim) and its
   * trim, a marker on the same track that drags. The status bar's IN/OUT meters
   * at card size — same track, same marker, same double-click to reset — with
   * the range of a trim rather than a master fader (−24 to +12 dB, 0 at two
   * thirds) and a chip saying who set it.
   *
   * Shown on hover, or always when the LEVEL pill’s Show all levels is on; the card
   * decides which (it is the card that knows it is hovered, or held open by
   * its CLIP badge or a drag).
   */
  interface Props {
    /** Linear post-trim peak from the engine. */
    peak: number;
    trimDb: number;
    /** The trim was set by auto level, not by hand. */
    auto: boolean;
    /** Slide the trim marker to a new value rather than jump: auto level just
        moved it, and the movement is what shows the change. Never during a
        drag, which must follow the pointer exactly. */
    glide?: boolean;
    /** The module is off: its trim waits, and the meter shows what passes. */
    bypassed: boolean;
    onSetTrim: (db: number) => void;
    /** A drag started or ended, so the card can hold the bar open for its
        length even when the pointer strays off the card. */
    onDraggingChange?: (dragging: boolean) => void;
  }

  let {
    peak,
    trimDb,
    auto,
    glide = false,
    bypassed,
    onSetTrim,
    onDraggingChange,
  }: Props = $props();

  const STEP_DB = 0.5;
  const span = MAX_TRIM_DB - MIN_TRIM_DB;
  const db = (value: number) => (value > 0.00001 ? Math.max(-60, 20 * Math.log10(value)) : -60);
  const peakDb = $derived(db(peak));
  const level = $derived(Math.max(0, Math.min(1, (peakDb + 60) / 60)));
  const hot = $derived(peakDb >= -3);
  const clipping = $derived(peakDb >= -0.1);
  const markerAt = $derived(`${((trimDb - MIN_TRIM_DB) / span) * 100}%`);
  const trimText = $derived(`${formatTrimDb(trimDb)} dB`);

  let dragging = false;
  let moved = false;
  let startX = 0;
  // Where the track was when the drag began: the drag maps the pointer against
  // this, not the live rect, so nothing that moves during the drag can change
  // which value a pointer position means.
  let dragBounds: DOMRect | null = null;

  const clampTrim = (value: number) =>
    Math.max(MIN_TRIM_DB, Math.min(MAX_TRIM_DB, Math.round(value / STEP_DB) * STEP_DB));

  function trimAt(event: PointerEvent) {
    const bounds = dragBounds ?? (event.currentTarget as HTMLElement).getBoundingClientRect();
    if (bounds.width <= 0) return trimDb;
    const t = Math.max(0, Math.min(1, (event.clientX - bounds.left) / bounds.width));
    return clampTrim(MIN_TRIM_DB + t * span);
  }

  function onpointerdown(event: PointerEvent) {
    event.preventDefault();
    const input = event.currentTarget as HTMLInputElement;
    input.focus();
    input.setPointerCapture(event.pointerId);
    dragging = true;
    dragBounds = input.getBoundingClientRect();
    onDraggingChange?.(true);
    moved = false;
    startX = event.clientX;
  }

  function onpointermove(event: PointerEvent) {
    if (!dragging) return;
    if (Math.abs(event.clientX - startX) >= 3) moved = true;
    if (moved) {
      const next = trimAt(event);
      if (next !== trimDb) onSetTrim(next);
    }
  }

  function onpointerup(event: PointerEvent) {
    const input = event.currentTarget as HTMLInputElement;
    if (input.hasPointerCapture(event.pointerId)) input.releasePointerCapture(event.pointerId);
    endDrag();
  }

  function endDrag() {
    if (!dragging) return;
    dragging = false;
    dragBounds = null;
    onDraggingChange?.(false);
  }

  // Non-passive so the wheel nudges the trim instead of scrolling the rack.
  function wheelAdjust(node: HTMLInputElement) {
    const onWheel = (event: WheelEvent) => {
      if (event.deltaY === 0) return;
      event.preventDefault();
      const next = clampTrim(trimDb + (event.deltaY < 0 ? STEP_DB : -STEP_DB));
      if (next !== trimDb) onSetTrim(next);
    };
    node.addEventListener('wheel', onWheel, { passive: false });
    return () => node.removeEventListener('wheel', onWheel);
  }
</script>

<!-- Both labels have fixed widths: the track takes what is left, and a label
     that grew with its text ("0", then "−10.5", or AUTO dropping off as the
     drag begins) resized the track under the pointer, moving the marker and
     what each pointer position meant — the bar flickered as it was dragged. -->
<div class="flex items-center gap-2" style:--level={level} style:--trim={markerAt}>
  <span
    class={cn(
      'w-[2.1rem] flex-none font-mono text-[.62rem] font-bold tracking-[.08em]',
      auto ? 'text-accent' : 'text-ink/55',
    )}>{auto ? 'AUTO' : 'OUT'}</span
  >
  <div class="relative h-[.35rem] min-w-0 flex-1 rounded-full bg-ink/10">
    <span class="absolute inset-0 overflow-hidden rounded-[inherit]">
      <span
        class={cn(
          'absolute inset-0 origin-left [transform:scaleX(var(--level))] rounded-[inherit] bg-ink/58 [transition:transform_70ms_linear]',
          hot && 'bg-hot',
          clipping && 'bg-danger',
        )}
      ></span>
    </span>
    <span
      class={cn(
        'pointer-events-none absolute top-1/2 left-(--trim) z-[1] h-[.75rem] w-[.14rem] -translate-1/2 rounded-full bg-ink',
        glide && 'bg-accent [transition:left_450ms_ease-out] motion-reduce:[transition:none]',
        bypassed && 'opacity-40',
      )}
      aria-hidden="true"
    ></span>
    <input
      class="absolute inset-x-0 inset-y-[-0.5rem] z-2 m-0 w-full cursor-ew-resize touch-none opacity-0"
      type="range"
      aria-label="Module output trim"
      aria-valuetext={trimText}
      title="{trimText}{auto ? ' · set by auto level' : ''} — drag to trim, double-click for 0 dB"
      min={MIN_TRIM_DB}
      max={MAX_TRIM_DB}
      step={STEP_DB}
      value={trimDb}
      {@attach wheelAdjust}
      {onpointerdown}
      {onpointermove}
      {onpointerup}
      onpointercancel={endDrag}
      ondblclick={(e) => {
        e.preventDefault();
        onSetTrim(0);
      }}
      oninput={(e) => onSetTrim(Number(e.currentTarget.value))}
    />
  </div>
  <span
    class={cn(
      'w-[2.4rem] flex-none text-right font-mono text-[.62rem] font-bold whitespace-nowrap tabular-nums',
      auto ? 'text-accent' : 'text-ink/70',
    )}>{formatTrimDb(trimDb)}</span
  >
</div>
