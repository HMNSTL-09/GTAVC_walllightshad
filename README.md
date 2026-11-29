# VC Wall Light — GTA Vice City Android (v1.09, ARM32, AML)

গাড়ির হেডলাইটের আলো শুধু মাটিতে নয়, **দেয়াল ও পিলারেও** পড়বে (SA এর "Optimized Wall Lights" এর মতো)।

## ১) GitHub দিয়ে .so বানানো
1. GitHub এ নতুন repository খুলো (Add file → Upload files)।
2. এই জিপের সব ফাইল আপলোড করো: `main.cpp`, `wallcore.h`, `aml_min.h`, `Android.mk`, `Application.mk`, `README.md`, আর `wallshad/coronaheadlightline.png`।
3. **Add file → Create new file** চেপে নামের ঘরে লেখো `.github/workflows/build.yml` (স্ল্যাশ দিলে ফোল্ডার নিজেই হবে)। ভেতরে `build.yml` ফাইলের লেখাটা পেস্ট করে Commit করো।
4. **Actions** ট্যাবে `Build VCWallLight` চলবে (৩–৫ মিনিট)। শেষ হলে নিচের **Artifacts** থেকে `VCWallLight` নামাও।
5. কোনো এরর এলে Actions এর লাল ধাপটির লগ আমাকে পাঠাও।

## ২) ইনস্টল
- `mods/libVCWallLight.so` → যেখানে তোমার অন্য AML মোড (.so) আছে (সাধারণত `Android/data/com.rockstargames.gtavc/files/mods/`)।
- গেম একবার চালালে নিজে থেকে তৈরি হবে:
  - `files/wallshad/` ফোল্ডার
  - ini: AML এর config ফোল্ডারে `net.user.vcwalllight.ini`
  - লগ: `files/wallshad/VCWallLight.log`

## ৩) wallshad ফোল্ডার
- `files/wallshad/` এ **শুধু `coronaheadlightline.png`** নামের ফাইল পড়া হবে। অন্য নামের ছবি উপেক্ষা করা হয়।
- PNG বা JPEG যেটাই হোক (তোমারটা আসলে JPEG) পড়তে পারবে।
- ফাইল না থাকলে গেমের নিজস্ব `coronaheadlightline` টেক্সচার ব্যবহার হবে।

## ৪) ini সেটিং (SA এর ini এর মতোই)
`Enabled`, `Size`, `Brightness`, `Range`, `ConeWidth`, `ConeHeight`, `TextureIndex`, `Rays`, `RayGrowth`, `PatchOverlap`, `MaxRaysX/Z`, `GroundNormalZ`, `ThinObjects`, `RayBudget`, `MaxLights` (সর্বোচ্চ ১৬), `MaxDistance`, `UpdateFrames`, `OriginForward/Height/Spread`।
বাড়তি `[VC]` সেকশন: `UseCustomTexture`, `SwapRB` (রঙ উল্টো দেখালে ১), `AutoQuality`, `MaxBuildMs`, `Debug`।
**ল্যাগ করলে:** `Rays` কমাও (যেমন 20) বা `UpdateFrames = 2` দাও।
