---
layout: page
title: HTTP API reference (OpenAPI)
---

<script setup>
import { onBeforeUnmount, onMounted, ref } from 'vue'
import { withBase } from 'vitepress'

const specUrl = withBase('/openapi.yaml')
const viewerUrl = ref('')
const viewer = ref(null)

// Keeps the section shown by Redoc in the address of this page.
function onMessage({ origin, data }) {
  if (origin === location.origin && typeof data?.openapiHash === 'string') {
    history.replaceState(history.state, '', data.openapiHash || location.pathname + location.search)
  }
}

// Shows the section of a link to this page that is opened while the page is shown.
function onHashChange() {
  const target = viewer.value?.contentWindow.location
  if (target && target.hash !== location.hash) target.replace(target.pathname + location.hash)
}

onMounted(() => {
  window.addEventListener('message', onMessage)
  window.addEventListener('hashchange', onHashChange)
  viewerUrl.value = withBase('/openapi-viewer.html') + location.hash
})
onBeforeUnmount(() => {
  window.removeEventListener('message', onMessage)
  window.removeEventListener('hashchange', onHashChange)
})
</script>

<div class="openapi-intro">

This reference is generated from the `osrm-routed` sources: the
<a :href="specUrl" download>OpenAPI 3.1 document</a> can be used with any OpenAPI tooling. It covers
the request parameters of all services; response objects are described on the
[HTTP API](/http) page.

</div>

<iframe v-if="viewerUrl" ref="viewer" :src="viewerUrl" class="openapi-viewer" title="HTTP API reference"></iframe>

<style>
.openapi-viewer {
  display: block;
  width: 100%;
  height: calc(100vh - var(--vp-nav-height, 64px));
  border: 0;
  background: #fff;
}
.openapi-intro {
  max-width: 960px;
  margin: 24px auto;
  padding: 0 24px;
}
</style>
