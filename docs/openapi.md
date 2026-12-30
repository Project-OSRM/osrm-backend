---
layout: page
title: HTTP API reference (OpenAPI)
---

<script setup>
import { onMounted, ref } from 'vue'
import { withBase } from 'vitepress'

// Pinned Redoc release, loaded from the CDN with Subresource Integrity.
const REDOC_URL = 'https://cdn.jsdelivr.net/npm/redoc@2.5.4/bundles/redoc.standalone.js'
const REDOC_SRI = 'sha384-w447zOpYfw/1Tv/5AK9NfHTlQIqE3RVR6KY62jCyy9zNDgO64cMwGGP1Fj0zJVf5'

const specUrl = withBase('/openapi.yaml')
const container = ref(null)
const failed = ref(false)

function loadRedoc() {
  if (window.Redoc) return Promise.resolve(window.Redoc)
  return new Promise((resolve, reject) => {
    const script = document.createElement('script')
    script.src = REDOC_URL
    script.integrity = REDOC_SRI
    script.crossOrigin = 'anonymous'
    script.onload = () => resolve(window.Redoc)
    script.onerror = reject
    document.head.appendChild(script)
  })
}

onMounted(async () => {
  try {
    const Redoc = await loadRedoc()
    Redoc.init(specUrl, { scrollYOffset: 64, hideHostname: true, expandResponses: '200' }, container.value)
  } catch {
    failed.value = true
  }
})
</script>

<div class="openapi-intro">

This reference is generated from the `osrm-routed` sources: the
<a :href="specUrl" download>OpenAPI 3.1 document</a> can be used with any OpenAPI tooling. It covers
the request parameters of all services; response objects are described on the
[HTTP API](/http) page.

<p v-if="failed">Redoc could not be loaded. Download the <a :href="specUrl">OpenAPI document</a> instead.</p>

</div>

<div ref="container" class="openapi-redoc"></div>

<style>
/* Redoc has a light theme only; keep it readable when VitePress is in dark mode */
.openapi-redoc {
  background: #fff;
  color: #333;
}
.openapi-intro {
  max-width: 960px;
  margin: 24px auto 0;
  padding: 0 24px;
}
</style>
