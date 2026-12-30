// SPDX-License-Identifier: BSD-3-Clause
// pad-models.js with ?models=profiles: the models of profiles-own instead of the page's primitives, loaded and
// moved by code this page did not write. three.js r188's XRControllerModelFactory fetches profilesList.json
// and the profile through the motion-controllers library it carries, loads the layout's .glb with GLTFLoader,
// looks up every node the profile's visual responses name and, on every frame, sets each value node between
// its min and max node from the library's values. Nothing here knows a node name or a button index: if a
// model moves, the profile and the model agree with the library.
//
// What this file adds: which profile ids are staged, the page's materials on the loaded meshes (the renderer's
// output is linear, see finish() in pad-models.js), a touch point that can be seen (the factory's is a 1 mm
// sphere), and an account of what moved, read back from the scene graph.
//
// Loaded only for ?models=profiles, so the three files it imports are not fetched by the default page.
import {XRControllerModelFactory} from '../vendor/three/0.188.0/examples/jsm/webxr/XRControllerModelFactory.js';

// The tree stage.mjs builds from profiles-own with the upstream build code: profilesList.json, <id>/profile.json, <id>/*.glb.
export const BASE = './profiles-own/dist/profiles';

export async function open(THREE, finish, base = BASE) {
  const response = await fetch(`${base}/profilesList.json`);
  if (!response.ok) throw Error(`${base}/profilesList.json: HTTP ${response.status}`);
  const list = await response.json(), materials = new Map();
  const dotGeometry = new THREE.SphereGeometry(0.0028, 10, 6);
  const dotMaterial = finish(new THREE.MeshLambertNodeMaterial({color: 0xffd040, emissive: 0xffd040, emissiveIntensity: 1}));
  // Called by the factory with each model's scene once it hangs under the controller model.
  const restyle = scene => scene.traverse(o => {
    if (!o.isMesh) return;
    if (o.geometry.type === 'SphereGeometry' && o.parent?.name.endsWith('_axes_touched_value')) { o.geometry = dotGeometry; o.material = dotMaterial; return; }
    const from = o.material;
    if (!materials.has(from.uuid)) {
      const glow = from.emissive?.getHex() ? 0.8 : 0;
      materials.set(from.uuid, finish(new THREE.MeshLambertNodeMaterial({color: from.color, emissive: from.color, emissiveIntensity: glow})));
    }
    o.material = materials.get(from.uuid);
  });
  const factory = new XRControllerModelFactory(null, restyle).setPath(base);
  const a = new THREE.Vector3(), q = new THREE.Quaternion();

  return {
    base, ids: Object.keys(list),
    // The first of a source's profile ids that is staged here, or null. The factory would otherwise ask for
    // its default profile, generic-trigger, which this tree does not have.
    has: profiles => Array.from(profiles ?? []).find(id => id in list) ?? null,
    // source: an XRInputSource, or an object with what the factory and the library read of one:
    // {targetRayMode: 'tracked-pointer', handedness, profiles, hand: null, gamepad}.
    create(source) {
      const holder = new THREE.Group(), model = factory.createControllerModel(holder);
      holder.add(model);
      holder.dispatchEvent({type: 'connected', data: source});
      return {holder, model};
    },
    loaded: made => made.model.children.length > 0,
    // What the library says of the controls and where the scene graph has the nodes now: every transform
    // node that is away from its place at rest, and every touch point that is shown.
    report(made) {
      const controller = made.model.motionController, moved = [], shown = [];
      if (!controller || !made.model.children.length) return {profile: controller?.id ?? null, asset: controller?.assetUrl ?? null, loaded: false, nodes: 0, moved, shown};
      let nodes = 0;
      for (const component of Object.values(controller.components)) for (const r of Object.values(component.visualResponses)) {
        if (!r.valueNode) continue;
        nodes++;
        if (r.valueNodeProperty === 'visibility') { if (r.valueNode.visible) shown.push(r.valueNodeName); continue; }
        const rest = r.componentProperty === 'xAxis' || r.componentProperty === 'yAxis' ? 0.5 : 0;
        const mm = 1000 * r.valueNode.position.distanceTo(a.lerpVectors(r.minNode.position, r.maxNode.position, rest));
        const deg = THREE.MathUtils.radToDeg(r.valueNode.quaternion.angleTo(q.slerpQuaternions(r.minNode.quaternion, r.maxNode.quaternion, rest)));
        if (mm > 0.01 || deg > 0.1) moved.push({node: r.valueNodeName, mm: +mm.toFixed(2), deg: +deg.toFixed(1)});
      }
      return {profile: controller.id, asset: controller.assetUrl, loaded: true, nodes, moved, shown};
    },
  };
}
