// SPDX-License-Identifier: BSD-3-Clause
// Checked edits for the pinned WebXR Samples tree. The original ZIP is never changed.
export const packedEdits = {
  'js/render/core/renderer.js': {
    before: '9f6332f6e3ea0ac2bdc84aa56bbee485dcf411116996e6de7550b66f0672da39',
    after: '92972c81c785d9dce7ec53bfef7d3fc365aef727cdead2881cead372a22dd0c0',
    edits: [
      ["    this._multiview = options.multiview && this._mv_ext;",
       `    this._multiview = options.multiview && this._mv_ext;
    // Portable stereo uses a single wide projection texture. The same
    // program draws the inline preview without rebuilding scene assets.
    this.packedStereo = !!options.packedStereo;`],
      ["    // Get the positions of the 'camera' for each view matrix.",
       `    if (this.packedStereo && views.length > 1) {
      const [left, right] = views.map(v => v.viewport);
      if (views.length !== 2 || !left || !right ||
          views[0].eyeIndex !== 0 || views[1].eyeIndex !== 1 ||
          left.x + left.width !== right.x || left.width !== right.width ||
          left.y !== right.y || left.height !== right.height) {
        throw Error('Packed stereo requires adjacent left/right viewports');
      }
      gl.viewport(left.x, left.y, left.width * 2, left.height);
    }

    // Get the positions of the 'camera' for each view matrix.`],
      [`        if (views.length == 1) {
          gl.uniformMatrix4fv(program.uniform.PROJECTION_MATRIX`,
       `        if (this.packedStereo) {
          const [left, right = left] = views;
          gl.uniformMatrix4fv(program.uniform.LEFT_PROJECTION_MATRIX, false, left.projectionMatrix);
          gl.uniformMatrix4fv(program.uniform.RIGHT_PROJECTION_MATRIX, false, right.projectionMatrix);
          gl.uniformMatrix4fv(program.uniform.LEFT_VIEW_MATRIX, false, left.viewMatrix);
          gl.uniformMatrix4fv(program.uniform.RIGHT_VIEW_MATRIX, false, right.viewMatrix);
          gl.uniform1f(program.uniform.splitX, views.length > 1 ? right.viewport.x : -1);
          if (program.uniform.leftCamera) gl.uniform3fv(program.uniform.leftCamera, this._cameraPositions[0]);
          if (program.uniform.rightCamera) gl.uniform3fv(program.uniform.rightCamera, this._cameraPositions[views.length - 1]);
        } else if (views.length == 1) {
          gl.uniformMatrix4fv(program.uniform.PROJECTION_MATRIX`],
      [`        if (views.length > 1) {
          if (view.viewport)`,
       `        if (views.length > 1 && !this.packedStereo) {
          if (view.viewport)`],
      [`          if (primitive._indexBuffer) {
            gl.drawElements`,
       `          if (this.packedStereo && views.length === 2) {
            if (primitive._indexBuffer) {
              gl.drawElementsInstanced(primitive._mode, primitive._elementCount,
                  primitive._indexType, primitive._indexByteOffset, 2);
            } else {
              gl.drawArraysInstanced(primitive._mode, 0, primitive._elementCount, 2);
            }
          } else if (primitive._indexBuffer) {
            gl.drawElements`],
      [`        if (this.multiview) {
          break;`,
       `        if (this.multiview || this.packedStereo) {
          break;`],
      [`      let fullVertexSource = vertexSource;
      if (this._motionVectorPass) {`,
       `      let fullVertexSource = vertexSource;
      if (this.packedStereo) {
        // Materials that use the eye index or camera position need the
        // instance's value, including skybox UVs and PBR specular vectors.
        fullVertexSource = vertexSource
            .replace('uniform vec3 CAMERA_POSITION;', 'uniform vec3 leftCamera, rightCamera;')
            .replaceAll('CAMERA_POSITION', '(gl_InstanceID == 0 ? leftCamera : rightCamera)')
            .replace('uniform int EYE_INDEX;', '')
            .replaceAll('EYE_INDEX', 'gl_InstanceID');
        fullVertexSource += \`
uniform mat4 LEFT_PROJECTION_MATRIX, LEFT_VIEW_MATRIX, RIGHT_PROJECTION_MATRIX, RIGHT_VIEW_MATRIX, MODEL_MATRIX;
uniform highp float splitX;
flat out highp int packedEye;
void main() {
  packedEye = gl_InstanceID;
  gl_Position = vertex_main(packedEye == 0 ? LEFT_PROJECTION_MATRIX : RIGHT_PROJECTION_MATRIX,
                            packedEye == 0 ? LEFT_VIEW_MATRIX : RIGHT_VIEW_MATRIX, MODEL_MATRIX);
  if (splitX >= 0.0) {
    gl_Position.x = 0.5 * (gl_Position.x + (packedEye == 0 ? -gl_Position.w : gl_Position.w));
  }
}
\`;
      } else if (this._motionVectorPass) {`],
      [`      if (this._motionVectorPass) {
        // Motion-vector shaders`,
       `      if (this.packedStereo) {
        // Eye frusta now share a viewport. Clip at the internal seam too.
        fullFragmentSource += \`
uniform highp float splitX;
flat in highp int packedEye;
out vec4 color;
void main() {
  if (splitX >= 0.0 && ((gl_FragCoord.x < splitX) != (packedEye == 0))) discard;
  color = fragment_main();
}
\`;
      } else if (this._motionVectorPass) {
        // Motion-vector shaders`],
    ],
  },
  'layers-samples/proj-multiview.html': {
    before: 'fb82a9197e158da652c0186d1e59ec4ccecf7a54b15bfd16e171a135432c9981',
    after: 'bede43c14a0547793d802fe28c805993c186fa786c69ea884bf6f973ec874bc8',
    edits: [
      ["      return tempWebGLContext.getExtension('OCULUS_multiview') != null;",
       "      return !!tempWebGLContext?.drawElementsInstanced;"],
      ["✔️- Multiview Supported",
       "Instanced stereo control (WebGL2, no multiview extension)"],
      ["        renderer = new Renderer(gl, true /* multiview */, do_antialias.checked);",
       "        renderer = new Renderer(gl, {packedStereo: true});"],
      ["textureType: \"texture-array\"",
       "textureType: \"texture\""],
    ],
  },
  'layers-samples/input-selection-spacewarp.html': {
    before: '0606194882a239a0250bc7309ae369a94a2a021e4d0376ac3caaf1cc3e811eeb',
    after: 'cb28c99a17f9e9aa5755b4d92b7043b7263619cbf3144d282ebaf264bab832d5',
    edits: [
      ["id=\"use_space_warp\" checked",
       "id=\"use_space_warp\""],
      ["id=\"use_multiview\" disabled>multiview",
       "id=\"use_multiview\" disabled>multiview (control uses packed stereo without Space Warp)"],
      ["          colorPassUsesMsaa = enableMsaa;",
       "          colorPassUsesMsaa = enableMsaa && spaceWarpEnabled;"],
      [`            multiview: enableMultiview,
            multisampledMultiview:`,
       `            packedStereo: !spaceWarpEnabled,
            multiview: spaceWarpEnabled && enableMultiview,
            multisampledMultiview:`],
      ["            textureType: 'texture-array',",
       "            textureType: spaceWarpEnabled ? 'texture-array' : 'texture',"],
      ["        const multiview = !!renderer.multiview;",
       `        if (renderer.packedStereo) {
          let viewsTexture;
          const views = pose.views.map(view => {
            const sub = xrGLFactory.getViewSubImage(layer, view);
            if (!viewsTexture) viewsTexture = sub.colorTexture;
            if (viewsTexture !== sub.colorTexture) throw Error('Not a packed XR projection');
            return createRenderView(session, view, sub, sub.viewport);
          });
          const vp = views[0].viewport;
          const depth = ensureColorDepthRenderbuffer(vp.width * 2, vp.height);
          gl.bindFramebuffer(gl.FRAMEBUFFER, colorFramebuffer);
          gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, viewsTexture, 0);
          gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, depth);
          if (!checkDrawFramebuffer('packed color')) return;
          gl.disable(gl.SCISSOR_TEST);
          gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
          scene.drawViewArray(views);
          discardFramebufferDepth(colorFramebuffer);
          return;
        }
        const multiview = !!renderer.multiview;`],
    ],
  },
  'tests/sponza.html': {
    before: '87075d2755396538f39d287cdbcead5ca15a6c7bfba08165eab1bd578b851591',
    after: 'fc4e7e324a426380a4d77b599b5094597c0c48270850f2e06aa7a6430f5838ad',
    edits: [
      ["Use multiview</label>",
       "Native multiview (control uses packed stereo)</label>"],
    ],
  },
  'js/webxr-sample-app.js': {
    before: 'b940edf2022ec576cedf7771f7e9442d1844b767540f73e829d2eb39b94d5a8b',
    after: '8c370d98756ac837e863d7c8d506470b793a2acb8904fd590b485c0f50e1f174',
    edits: [
      ["      this.renderer = new Renderer(this.gl);",
       "      this.renderer = new Renderer(this.gl, {packedStereo: true});"],
      [`    const useMultiview = !!(session.isImmersive && this.options.useMultiview &&
        this.renderer.multiviewExtension);
    const renderer = new Renderer(gl, useMultiview, useMultiview);
    renderer.globalLightDir = this.renderer.globalLightDir;
    renderer.globalLightColor = this.renderer.globalLightColor;
    this.renderer = renderer;
    this.scene.setRenderer(renderer);

`,
       `    const useMultiview = false;

`],
      [`    this.renderer = new Renderer(this.gl);
    this.scene.setRenderer(this.renderer);`,
       "    // Keep the same packed renderer for the inline preview."],
    ],
  },
  'webgpu/input-selection-benchmark.html': {
    before: 'f915a5f635befb27c926378409f5c09c376efd51ee62c93bd4108c100bf7468f',
    after: '1e8529e70ad5b123230f29ab89f9ebb688904e138686245f7cdaf2003803a544',
    edits: [
      ["id=\"use_multiview\" disabled>multiview",
       "id=\"use_multiview\" disabled>native multiview (control uses packed stereo)"],
      ["          viewInstancing: enableViewInstancing,",
       `          packedStereo: !!binding && !spaceWarpEnabled && !enableViewInstancing,
          viewInstancing: enableViewInstancing,`],
      ["        layer = binding.createProjectionLayer(layerInit);",
       `        if (!spaceWarpEnabled && !viewInstancingEnabled) {
          // The fallback resolves to a packed texture and copies each half
          // into the corresponding XR texture-array slice in the same submit.
          layerInit.textureUsage = GPUTextureUsage.RENDER_ATTACHMENT |
              GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC;
        }
        layer = binding.createProjectionLayer(layerInit);`],
      ["        if (viewInstancingEnabled && pose.views.length > 0) {",
       `        if (renderer.packedStereo) {
          const views = pose.views.map(view => {
            const sub = binding.getViewSubImage(layer, view);
            const renderView = new WebXRGPUView(view, sub, null, null);
            renderView.xrColor = sub.colorTexture;
            renderView.xrSlice = sub.getViewDescriptor().baseArrayLayer ?? 0;
            applyBenchmarkViewOverrides(frame, renderView);
            return renderView;
          });
          scene.drawViewArray(views);
          return;
        }

        if (viewInstancingEnabled && pose.views.length > 0) {`],
      [`        renderer = null;
        motionRenderer = null;`,
       `        renderer?.releasePackedStereo();
        renderer = null;
        motionRenderer = null;`],
    ],
  },
  'js/render/core/renderer-gpu.js': {
    before: 'af25321a9b22de9ee2a5e0dfd639cf365f52a880d8e1422160540af80be4fe8d',
    after: '6c4e73e4dd73c4175a6aac82b6c65a56c3fad545daf5fd7ecf1d479448b1ee16',
    edits: [
      ["    this._viewInstancing = !!options.viewInstancing;",
       `    this.packedStereo = !!options.packedStereo;
    this._viewInstancing = !!options.viewInstancing || this.packedStereo;`],
      ["        !this._viewInstancing ||",
       "        !this._viewInstancing || this.packedStereo ||"],
      ["          this._viewInstancingWgslEnable);",
       `          this._viewInstancingWgslEnable);
      if (this.packedStereo) {
        // Reuse the sample's stereo uniforms and materials. Each instance
        // transforms into its own half of the viewport. Clip the inside
        // edge after shading so texture derivatives remain well-defined.
        wgslSource = wgslSource
            .replace(/^enable [^;]+;\\n/, '')
            .replace('@builtin(view_index)', '@builtin(instance_index)')
            .replace('struct VertexOutput {', \`struct VertexOutput {
  @location(7) @interpolate(flat) packedEye: u32,\`)
            .replace('return output;', \`output.packedEye = viewIndex;
  output.position.x = 0.5 * (output.position.x +
      select(-output.position.w, output.position.w, viewIndex == 1u));
  return output;\`)
            .replace('@fragment\\nfn fs_main(input: VertexOutput) -> @location(0) vec4f',
                     'fn shade(input: VertexOutput) -> vec4f');
        wgslSource += \`
@fragment
fn fs_main(input: VertexOutput) -> @location(0) vec4f {
  let color = shade(input);
  let splitX = frame.cameraPositions[0].w;
  if ((input.position.x < splitX) != (input.packedEye == 0u)) { discard; }
  return color;
}
\`;
      }`],
      [`    if (this._viewInstancing) {
      this._drawViewInstanced(views);`,
       `    if (this.packedStereo) {
      this._drawPackedStereo(views);
      return;
    }

    if (this._viewInstancing) {
      this._drawViewInstanced(views);`],
      ["    frameData.set(this._globalLightDir, 104);",
       `    if (this.packedStereo) frameData[99] = views[0].viewport.width;
    frameData.set(this._globalLightDir, 104);`],
      ["  _drawViewInstanced(views) {",
       `  releasePackedStereo() {
    this._packedColor?.destroy();
    this._packedColor = null;
    for (const attachment of [...this._msaaColorAttachments, ...this._msaaDepthAttachments]) {
      attachment?.texture.destroy();
    }
    this._msaaColorAttachments.length = this._msaaDepthAttachments.length = 0;
  }

  _drawPackedStereo(views) {
    const [left, right] = views;
    if (views.length !== 2 || left.eye !== 'left' || right.eye !== 'right' ||
        left.xrColor !== right.xrColor || left.xrSlice === right.xrSlice ||
        left.viewport.width !== right.viewport.width ||
        left.viewport.height !== right.viewport.height) {
      throw Error('Expected a pair of XR color slices');
    }
    const {width, height} = left.viewport;
    if (!this._packedColor || this._packedColor.width !== width * 2 ||
        this._packedColor.height !== height) {
      this.releasePackedStereo();
      this._packedColor = this._device.createTexture({
        size: [width * 2, height], format: this._colorFormat,
        usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC,
      });
      this._packedView = this._packedColor.createView();
    }
    const msaa = this._sampleCount > 1;
    const color = msaa ? this._getMsaaAttachment(
        this._msaaColorAttachments, 0, width * 2, height, this._colorFormat).view :
        this._packedView;
    const depth = this._getMsaaAttachment(
        this._msaaDepthAttachments, 0, width * 2, height, this._depthFormat).view;
    const uniform = this._getFrameUniform(0);
    this._writeViewInstancingFrameUniform(views, uniform);
    const encoder = this._device.createCommandEncoder();
    const pass = encoder.beginRenderPass({
      colorAttachments: [{
        view: color, resolveTarget: msaa ? this._packedView : undefined,
        loadOp: 'clear', storeOp: msaa ? 'discard' : 'store',
        clearValue: {r:0, g:0, b:0, a:0},
      }],
      depthStencilAttachment: {
        view: depth, depthLoadOp: 'clear', depthClearValue: 1, depthStoreOp: 'discard',
      },
    });
    pass.setBindGroup(0, uniform.bindGroup);
    this._encodeRenderPrimitives(pass);
    pass.end();
    for (const [i, eye] of views.entries()) {
      encoder.copyTextureToTexture(
          {texture: this._packedColor, origin: [i * width, 0, 0]},
          {texture: eye.xrColor, origin: [eye.viewport.x, eye.viewport.y, eye.xrSlice]},
          [width, height, 1]);
    }
    this._device.queue.submit([encoder.finish()]);
  }

  _drawViewInstanced(views) {`],
      ["passEncoder.drawIndexed(primitive._elementCount);",
       "passEncoder.drawIndexed(primitive._elementCount, this.packedStereo ? 2 : 1);"],
      ["passEncoder.draw(primitive._elementCount);",
       "passEncoder.draw(primitive._elementCount, this.packedStereo ? 2 : 1);"],
    ],
  },
};
