<script lang="ts">
  import { CaretLeftIcon, CaretRightIcon } from 'phosphor-svelte';
  import type { PluginPreset } from '../../lib/engine/types';
  import { presetSections } from '../../lib/engine/pluginPresets';
  import Popover from '../../lib/components/Popover.svelte';

  /** The plugin's own presets, on the card: step with the arrows, or tap the
      name for the list. Sized for a finger, and there in Perform too. */
  interface Props {
    /** The last one loaded, if the module has not been given another sound since. */
    current?: PluginPreset;
    onStep: (delta: 1 | -1) => void;
    onList: () => Promise<PluginPreset[]>;
    onLoad: (index: number) => void;
  }

  let { current, onStep, onList, onLoad }: Props = $props();

  let open = $state(false);
  let presets = $state.raw<PluginPreset[] | null>(null);
  const sections = $derived(presetSections(presets ?? []));

  async function fetchList() {
    presets = null;
    presets = await onList().catch(() => []);
  }

  const isCurrent = (group: string, name: string) =>
    current?.name === name && (current.group ?? '') === group;

  /** A long list opens where the player already is. */
  function reveal(el: HTMLElement, selected: boolean) {
    if (selected) el.scrollIntoView({ block: 'center' });
  }
</script>

<div class="preset-bar">
  <button type="button" class="preset-step" aria-label="Previous preset" onclick={() => onStep(-1)}>
    <CaretLeftIcon size={16} weight="bold" aria-hidden="true" />
  </button>
  <Popover bind:open maxHeight={440} gap={4} panelClass="w-64" onOpen={() => void fetchList()}>
    {#snippet trigger(props)}
      <button {...props} class="preset-name" aria-label="Presets">
        <span class={['truncate', !current && 'text-muted']}>{current?.name ?? 'Presets'}</span>
      </button>
    {/snippet}
    <ul class="overflow-y-auto pb-1" role="listbox" aria-label="Presets">
      {#each sections as section (section.presets[0].index)}
        {#if section.group}
          <li
            role="presentation"
            class="sticky top-0 z-10 truncate bg-menu px-3 py-1.5 text-[.65rem] font-semibold tracking-wide text-muted uppercase"
          >
            {section.group}
          </li>
        {/if}
        {#each section.presets as p (p.index)}
          {@const selected = isCurrent(section.group, p.name)}
          <li role="option" aria-selected={selected} {@attach (el) => reveal(el, selected)}>
            <button
              type="button"
              class="block w-full cursor-pointer truncate px-3 py-2.5 text-left text-sm hover:bg-ink/10 {selected
                ? 'text-accent'
                : 'text-ink/80'}"
              onclick={() => {
                onLoad(p.index);
                open = false;
              }}
            >
              {p.name}
            </button>
          </li>
        {/each}
      {:else}
        <li class="px-3 py-2.5 text-center text-xs text-muted">
          {presets ? 'No presets' : 'Loading…'}
        </li>
      {/each}
    </ul>
  </Popover>
  <button type="button" class="preset-step" aria-label="Next preset" onclick={() => onStep(1)}>
    <CaretRightIcon size={16} weight="bold" aria-hidden="true" />
  </button>
</div>

<style>
  /* `width: 0; min-width: 100%`: takes the width the card already has and never
     asks for more, so a long name cannot stretch it. */
  .preset-bar {
    display: flex;
    width: 0;
    min-width: 100%;
    height: 38px;
    flex: none;
    border-top: 1px solid color-mix(in srgb, var(--color-ink) 10%, transparent);
  }
  .preset-bar :global(button) {
    cursor: pointer;
    touch-action: manipulation;
  }
  .preset-step {
    display: flex;
    width: 38px;
    flex: none;
    align-items: center;
    justify-content: center;
    color: var(--color-muted);
  }
  .preset-name {
    display: flex;
    min-width: 0;
    height: 100%;
    flex: 1 1 0;
    align-items: center;
    justify-content: center;
    font-size: 0.8rem;
    color: var(--color-ink);
  }
  .preset-step:hover,
  .preset-name:hover {
    background: color-mix(in srgb, var(--color-ink) 7%, transparent);
    color: var(--color-ink);
  }
</style>
