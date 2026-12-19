# Installing on iOS

You can run VCMI on iOS 12.0 and later, all devices are supported. If you wish to run on iOS 10 or 11, you should build from source, see [How to build VCMI (iOS)](../developers/Building_iOS.md).

## Step 1: Download and install VCMI

### Via TestFlight

We're on the road to publish VCMI on the AppStore and we have TestFlight now! Please join:

- development version (the latest state of `develop` branch): <https://testflight.apple.com/join/nheXUXWA>
- the latest release: <https://testflight.apple.com/join/pJWHSbmu>

If you already have VCMI installed from TestFlight and want to switch dev/release versions:

1. open TestFlight app
2. select VCMI
3. press Stop Testing in the bottom

Note that when switching from development version to the latest release, it's heavily recommended to delete VCMI development app before installing the release as there are a lot of incompatibilities.

**[Continue to Step 2: Installing Heroes III data files](#step-2-installing-heroes-iii-data-files)**

### Via Windows or macOS

Choose your computer and expand one installation method.

<details>
<summary><strong>Windows</strong></summary>

<dl><dd>
<details>
<summary><strong>iLoader</strong> (recommended) — install an IPA without iTunes</summary>
<br>

<p>You need a Windows x64 PC, a USB data cable and an Apple Account. A free account is enough. We tested iLoader 2.4.5 on Windows 11 x64 without iTunes, iCloud, Bonjour or the Apple Devices app.</p>

<p><strong>Set up your PC once</strong></p>
<p>If iLoader already detects your device, skip to <strong>Install VCMI</strong>.</p>
<ol>
  <li>Download and install <a href="https://swcdn.apple.com/content/downloads/20/49/047-76422/qcw2a7028lr8yp4rdkrfyzkvlhi9q1gg2g/AppleMobileDeviceSupport64.msi"><code>AppleMobileDeviceSupport64.msi</code></a> from Apple.</li>
  <li>Download and install <a href="https://github.com/nab138/iloader/releases/latest"><code>iloader-windows-x64.exe</code></a> from the iLoader releases page.</li>
</ol>

<p><strong>Install VCMI</strong></p>
<ol>
  <li>Download <code>VCMI-iOS.ipa</code> from the <a href="https://github.com/vcmi/vcmi/releases/latest">latest release</a> (recommended) or choose an <code>.ipa</code> file from the <a href="https://builds.vcmi.download/branch/develop/iOS/">daily iOS builds</a>.</li>
  <li>Connect your unlocked iPhone or iPad by USB. If prompted, tap <strong>Trust</strong> and enter your device passcode.</li>
  <li>Open iLoader, select your device under <strong>Devices</strong> and sign in to your Apple Account. Complete two-factor authentication if prompted.</li>
  <li>Under <strong>Installers</strong>, click <strong>Import IPA</strong>, select the VCMI <code>.ipa</code> file and wait for installation to finish.</li>
</ol>

<p><strong>Open VCMI for the first time</strong></p>
<ol>
  <li>On your iPhone or iPad, open <strong>Settings → General → VPN &amp; Device Management</strong>. On older versions such as iOS 12, choose <strong>Device Management</strong> instead.</li>
  <li>Under <strong>Developer App</strong>, select the account you used in iLoader and tap <strong>Trust</strong>.</li>
  <li><strong>iOS 16 or later / iPadOS 16 or later</strong> — Open <strong>Settings → Privacy &amp; Security → Developer Mode</strong> and turn it on. Restart your device and confirm when prompted.</li>
  <li>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</li>
</ol>

<dl><dd>
<details>
<summary>Renew the signing profile for a free Apple Account</summary>
<br>

<p>With a <a href="https://developer.apple.com/support/compare-memberships/">free Apple Account</a>, the signing profile expires after seven days. To renew it, reconnect your device, select it in iLoader and sign in with the same account. Use <strong>Import IPA</strong> to reinstall VCMI from the same IPA or a newer build.</p>
</details>

<details>
<summary>iLoader cannot find my device</summary>
<br>

<ul>
  <li>If you see <code>Failed to connect to usbmuxd</code>, open <strong>Services</strong> (<code>services.msc</code>) on Windows and start or restart <strong>Apple Mobile Device Service</strong>. If the service is missing, install Apple Mobile Device Support as described above.</li>
  <li>If the device is missing from <strong>Devices</strong>, check Windows Update for the Apple USB driver. Reconnect your unlocked device and click <strong>Refresh</strong> in iLoader.</li>
</ul>
</details>
</dd></dl>
</details>

<details id="via-altstore-classic">
<summary><strong>AltStore Classic</strong> — add the VCMI source</summary>
<br>

<p>To install <a href="https://altstore.io/">AltStore Classic</a>, follow the official instructions for your operating system:</p>
<ul>
  <li><a href="https://faq.altstore.io/altstore-classic/how-to-install-altstore-windows">AltStore Windows Classic</a></li>
</ul>

<p id="add-source-via-deeplink"><strong>Add source via deeplink</strong></p>
<p>Simply tap this link on your iOS device: <a href="altstore-classic://source?url=https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json">Add VCMI to AltStore Classic</a></p>
<p>Confirm the source, open the VCMI entry and tap <strong>FREE</strong>.</p>

<dl><dd>
<details id="add-source-manually">
<summary>Add source manually</summary>
<br>
<p>In the iOS AltStore app:</p>
<ol>
  <li>Go to <strong>Sources</strong> tab.</li>
  <li>Press the <strong>+</strong> button in the top-left corner.</li>
  <li>Paste link: <a href="https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json">https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json</a></li>
  <li>Press the <strong>+</strong> button on the right of the VCMI entry and confirm adding the source.</li>
  <li>Tap the new VCMI entry.</li>
  <li>Press the <strong>FREE</strong> button to install and wait for the installation to finish.</li>
</ol>
</details>

<details>
<summary>Install an IPA you already downloaded</summary>
<br>
<ul>
  <li>In AltStore: Go to <strong>My Apps</strong>, press the <strong>+</strong> button, and select <code>VCMI-iOS.ipa</code> to install.</li>
</ul>
</details>
</dd></dl>

<p>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</p>

<dl><dd>
<details>
<summary>Wi-Fi sync in iTunes</summary>
<br>

<p><strong>Troubleshooting Tip:</strong> If you encounter issues enabling "Sync with this iOS device over Wi-Fi," click the rectangular icon under "Account" in iTunes. See the example below:</p>
<p><img src="https://vcmi.eu/players/images/itunes.jpg" alt="iTunes" /></p>
</details>

<details id="troubleshooting-keeping-your-alternative-store-updated">
<summary>Troubleshooting: Keeping your Alternative Store updated</summary>
<br>

<p>If iTunes does not connect to your device over WiFi despite enabling the Sync over WiFi option, every 7 days you need to open Alt Store or the alternative. Clicking Update All or click Update App on both VCMI and the store separately works. Do the following on PC:</p>
<ol>
  <li>Search for <code>cmd</code>. Right click on it and ‘Run as administrator’.</li>
  <li>Copy the command below. It stops the ‘Apple Mobile Device service’.</li>
</ol>
<pre><code class="language-sh">net stop "Apple Mobile Device Service"
</code></pre>
<ol start="3">
  <li>Copy the command below and restart the ‘Apple Mobile Device Service’.</li>
</ol>
<pre><code class="language-sh">net start "Apple Mobile Device Service"
</code></pre>
<p>In case you don't update the store in the alloted time and it expires, it won't load. Reloading the store is easy enough. Simply</p>
<ul>
  <li>Connect you iOS device to your PC/MAC</li>
  <li>Complete step 9 of the AltStore Manual (trust your Apple ID) again</li>
  <li>Install Altstore on your device</li>
  <li>Update VCMI and play as normal</li>
</ul>
<p><img src="https://github.com/user-attachments/assets/836c9a2e-7830-46eb-ab54-ef9dbb34c8f4" alt="image" /></p>
<p>You do not need to delete any files on your PC/MAC/iOS device or reboot anything to revive the Alt store or VCMI.</p>
</details>
</dd></dl>
</details>

<details id="via-other-sideloading-methods">
<summary><strong>SideStore</strong> — add the VCMI source</summary>
<br>

<ol>
  <li>Follow the <a href="https://docs.sidestore.io/">SideStore installation guide</a> for Windows.</li>
  <li>On your iPhone or iPad, tap <a href="sidestore://source?url=https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json">Add VCMI to SideStore</a> and confirm.</li>
  <li>Open the VCMI entry in SideStore and install it.</li>
</ol>

<dl><dd>
<details>
<summary>Add source manually</summary>
<br>
<p>Open <strong>Sources</strong> in SideStore, tap <strong>+</strong> and paste the following URL.</p>
<pre><code>https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json</code></pre>
</details>
</dd></dl>
<p>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</p>
</details>

<details>
<summary><strong>Sideloadly</strong> — sign and install an IPA</summary>
<br>

<ol>
  <li>Follow the <a href="https://sideloadly.io/">Sideloadly instructions for Windows</a> to install the desktop versions of iTunes and iCloud, then download and install Sideloadly.</li>
  <li>Download <code>VCMI-iOS.ipa</code> from the <a href="https://github.com/vcmi/vcmi/releases/latest">latest release</a> (recommended) or choose an <code>.ipa</code> file from the <a href="https://builds.vcmi.download/branch/develop/iOS/">daily iOS builds</a>.</li>
  <li>Connect your unlocked iPhone or iPad by USB. If prompted, tap <strong>Trust</strong> and enter your device passcode.</li>
  <li>Open Sideloadly, select your device and drag the IPA into the window.</li>
  <li>Enter your Apple Account email, start the installation and complete sign-in when prompted.</li>
</ol>
<p>If prompted, trust your account under <strong>Settings → General → VPN &amp; Device Management</strong> (or <strong>Device Management</strong> on older versions). On iOS 16 or later and iPadOS 16 or later, enable <strong>Developer Mode</strong> under <strong>Settings → Privacy &amp; Security</strong> and restart your device.</p>
<p>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</p>
</details>

<details id="manual-ipa-windows">
<summary><strong>Manual IPA installation</strong> — iTunes</summary>
<br>

<ul>
  <li><strong>Latest Release (Recommended):</strong> <a href="https://github.com/vcmi/vcmi/releases/latest">https://github.com/vcmi/vcmi/releases/latest</a></li>
  <li><strong>Daily Builds:</strong> <a href="https://builds.vcmi.download/branch/develop/iOS/">https://builds.vcmi.download/branch/develop/iOS/</a></li>
</ul>
<p>To run on a non-jailbroken device, you need to sign the IPA file. Here are your options:</p>
<ul>
  <li><strong>Sign on Any OS:</strong> Use <a href="https://github.com/indygreg/PyOxidizer/tree/main/tugger-code-signing">Rust</a> or an <a href="https://github.com/zhlynn/zsign">alternative project in C++</a>. Note: You will need signing assets (a private key and provisioning profile).</li>
</ul>
<p id="installing-the-ipa-file-windows"><strong>Installing the IPA File</strong></p>
<ul>
  <li>Using iTunes: Drag and drop the IPA file into your iOS device.</li>
</ul>
<p>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</p>
</details>
</dd></dl>

</details>

<details>
<summary><strong>macOS</strong></summary>

<dl><dd>
<details>
<summary><strong>iLoader</strong> — install an IPA over USB</summary>
<br>

<p>You need a USB data cable and an Apple Account. A free account is enough.</p>
<p><strong>Set up your Mac once</strong></p>
<p>Download <a href="https://github.com/nab138/iloader/releases/latest"><code>iloader-darwin-universal.dmg</code></a> from the iLoader releases page. Open the disk image and drag iLoader to <strong>Applications</strong>.</p>

<p><strong>Install VCMI</strong></p>
<ol>
  <li>Download <code>VCMI-iOS.ipa</code> from the <a href="https://github.com/vcmi/vcmi/releases/latest">latest release</a> (recommended) or choose an <code>.ipa</code> file from the <a href="https://builds.vcmi.download/branch/develop/iOS/">daily iOS builds</a>.</li>
  <li>Connect your unlocked iPhone or iPad by USB. If prompted, tap <strong>Trust</strong> and enter your device passcode.</li>
  <li>Open iLoader, select your device under <strong>Devices</strong> and sign in to your Apple Account. Complete two-factor authentication if prompted.</li>
  <li>Under <strong>Installers</strong>, click <strong>Import IPA</strong>, select the VCMI <code>.ipa</code> file and wait for installation to finish.</li>
</ol>

<p><strong>Open VCMI for the first time</strong></p>
<ol>
  <li>On your iPhone or iPad, open <strong>Settings → General → VPN &amp; Device Management</strong>. On older versions such as iOS 12, choose <strong>Device Management</strong> instead.</li>
  <li>Under <strong>Developer App</strong>, select the account you used in iLoader and tap <strong>Trust</strong>.</li>
  <li><strong>iOS 16 or later / iPadOS 16 or later</strong> — Open <strong>Settings → Privacy &amp; Security → Developer Mode</strong> and turn it on. Restart your device and confirm when prompted.</li>
  <li>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</li>
</ol>

<dl><dd>
<details>
<summary>Renew the signing profile for a free Apple Account</summary>
<br>

<p>With a <a href="https://developer.apple.com/support/compare-memberships/">free Apple Account</a>, the signing profile expires after seven days. To renew it, reconnect your device, select it in iLoader and sign in with the same account. Use <strong>Import IPA</strong> to reinstall VCMI from the same IPA or a newer build.</p>
</details>
</dd></dl>
</details>

<details id="via-altstore-classic-macos">
<summary><strong>AltStore Classic</strong> — add the VCMI source</summary>
<br>

<p>To install <a href="https://altstore.io/">AltStore Classic</a>, follow the official instructions for your operating system:</p>
<ul>
  <li><a href="https://faq.altstore.io/altstore-classic/how-to-install-altstore-macos">AltStore macOS Classic</a></li>
</ul>

<p id="add-source-via-deeplink-macos"><strong>Add source via deeplink</strong></p>
<p>Simply tap this link on your iOS device: <a href="altstore-classic://source?url=https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json">Add VCMI to AltStore Classic</a></p>
<p>Confirm the source, open the VCMI entry and tap <strong>FREE</strong>.</p>

<dl><dd>
<details id="add-source-manually-macos">
<summary>Add source manually</summary>
<br>
<p>In the iOS AltStore app:</p>
<ol>
  <li>Go to <strong>Sources</strong> tab.</li>
  <li>Press the <strong>+</strong> button in the top-left corner.</li>
  <li>Paste link: <a href="https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json">https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json</a></li>
  <li>Press the <strong>+</strong> button on the right of the VCMI entry and confirm adding the source.</li>
  <li>Tap the new VCMI entry.</li>
  <li>Press the <strong>FREE</strong> button to install and wait for the installation to finish.</li>
</ol>
</details>

<details>
<summary>Install an IPA you already downloaded</summary>
<br>
<ul>
  <li>In AltStore: Go to <strong>My Apps</strong>, press the <strong>+</strong> button, and select <code>VCMI-iOS.ipa</code> to install.</li>
</ul>
</details>
</dd></dl>

<p>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</p>
</details>

<details id="via-other-sideloading-methods-macos">
<summary><strong>SideStore</strong> — add the VCMI source</summary>
<br>

<ol>
  <li>Follow the <a href="https://docs.sidestore.io/">SideStore installation guide</a> for macOS.</li>
  <li>On your iPhone or iPad, tap <a href="sidestore://source?url=https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json">Add VCMI to SideStore</a> and confirm.</li>
  <li>Open the VCMI entry in SideStore and install it.</li>
</ol>

<dl><dd>
<details>
<summary>Add source manually</summary>
<br>
<p>Open <strong>Sources</strong> in SideStore, tap <strong>+</strong> and paste the following URL.</p>
<pre><code>https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json</code></pre>
</details>
</dd></dl>
<p>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</p>
</details>

<details>
<summary><strong>Sideloadly</strong> — sign and install an IPA</summary>
<br>

<ol>
  <li>Download and install <a href="https://sideloadly.io/">Sideloadly for macOS</a>.</li>
  <li>Download <code>VCMI-iOS.ipa</code> from the <a href="https://github.com/vcmi/vcmi/releases/latest">latest release</a> (recommended) or choose an <code>.ipa</code> file from the <a href="https://builds.vcmi.download/branch/develop/iOS/">daily iOS builds</a>.</li>
  <li>Connect your unlocked iPhone or iPad by USB. If prompted, tap <strong>Trust</strong> and enter your device passcode.</li>
  <li>Open Sideloadly, select your device and drag the IPA into the window.</li>
  <li>Enter your Apple Account email, start the installation and complete sign-in when prompted.</li>
</ol>
<p>If prompted, trust your account under <strong>Settings → General → VPN &amp; Device Management</strong> (or <strong>Device Management</strong> on older versions). On iOS 16 or later and iPadOS 16 or later, enable <strong>Developer Mode</strong> under <strong>Settings → Privacy &amp; Security</strong> and restart your device.</p>
<p>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</p>
</details>

<details id="alternative-step-1-download-and-install-vcmi">
<summary><strong>Manual IPA installation</strong> — Xcode or Apple Configurator</summary>
<br>

<ul>
  <li><strong>Latest Release (Recommended):</strong> <a href="https://github.com/vcmi/vcmi/releases/latest">https://github.com/vcmi/vcmi/releases/latest</a></li>
  <li><strong>Daily Builds:</strong> <a href="https://builds.vcmi.download/branch/develop/iOS/">https://builds.vcmi.download/branch/develop/iOS/</a></li>
</ul>
<p>To run on a non-jailbroken device, you need to sign the IPA file. Here are your options:</p>
<ul>
  <li><strong>Sign with a Tool:</strong> Use the <a href="https://dantheman827.github.io/ios-app-signer/">iOS App Signer</a> and refer to this <a href="https://forum.kodi.tv/showthread.php?tid=245978">Kodi guide</a> (the process is similar).</li>
  <li><strong>Create Signing Assets on macOS:</strong> Follow <a href="https://github.com/kambala-decapitator/xcode-auto-signing-assets">this guide</a>. Replace <code>your.bundle.id</code> with a unique identifier, such as <code>com.MY-NAME.vcmi</code>.</li>
  <li><strong>Sign on Any OS:</strong> Use <a href="https://github.com/indygreg/PyOxidizer/tree/main/tugger-code-signing">Rust</a> or an <a href="https://github.com/zhlynn/zsign">alternative project in C++</a>. Note: You will need signing assets (a private key and provisioning profile).</li>
</ul>
<p id="installing-the-ipa-file"><strong>Installing the IPA File</strong></p>
<p>Use Xcode or Apple Configurator (available for free on the Mac App Store). Apple Configurator also allows command-line installations. Here’s an example:</p>
<pre><code class="language-sh">/Applications/Apple\ Configurator.app/Contents/MacOS/cfgutil install-app ~/Desktop/vcmi.ipa
</code></pre>
<p>Open VCMI and continue to <a href="#step-2-installing-heroes-iii-data-files">Step 2</a>.</p>
</details>
</dd></dl>

</details>

<details>
<summary>Other options — AltDirect and TrollStore</summary>
<br>

<ul>
  <li>Others: go to <a href="https://stikstore.app/altdirect/">https://stikstore.app/altdirect/</a> and paste link: <a href="https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json">https://github.com/vcmi/vcmi-updates/raw/refs/heads/master/altstore/altstore.json</a></li>
  <li><strong>For iOS 14.0–15.4.1:</strong> Use <a href="https://github.com/opa334/TrollStore">TrollStore</a>.</li>
</ul>
</details>

## Step 2: Installing Heroes III data files

[GOG offline installer](#gog-offline-installer) · [Copy existing game files](#alternative-step-2-installing-heroes-iii-data-files)

### GOG offline installer

a) If you purchased HoMM3 on [GOG](https://www.gog.com/de/game/heroes_of_might_and_magic_3_complete_edition), you can download the required files directly on your device.

gog.com download page:
![GoG-Installer](images/gog_offline_installer.png)

b) Launch the VCMI app on your device. The launcher will prompt you to upload two files to complete the installation.

c) First, select the **.exe** file, then select the **.bin** file.

![image](https://github.com/user-attachments/assets/9a02a76f-bb2e-45ad-b2fe-ffd97112021f)

d) The process may take a few seconds. Please be patient.

**[Continue to Step 3: Configuration settings](#step-3-configuration-settings)**

<details id="alternative-step-2-installing-heroes-iii-data-files">
<summary><strong>Copy existing game files</strong> — Finder, iTunes, Files or Xcode</summary>
<br>

<p><strong>Note:</strong> To save space and time, you can skip downloading the <code>VIDEO.VID</code> file from the <strong>Data</strong> folder if you don’t need in-game videos. You may also skip the <strong>Mp3</strong> directory if you don't need music.</p>

<dl><dd>
<details>
<summary>Step 2.a: Using Finder or Windows Explorer</summary>
<br>

<ol>
  <li><p>Upload the following directories to your device:</p>
<ul>
  <li><strong>Data</strong></li>
  <li><strong>Maps</strong></li>
  <li><strong>Mp3</strong> (optional)</li>
</ul>
</li>
  <li><p>Use Finder (macOS) or iTunes (Windows/macOS 10.14 or earlier). Mods can also be added by uploading the <strong>Mods</strong> directory.</p>
</li>
  <li><p>Follow <a href="https://support.apple.com/en-us/HT210598">Apple’s guide</a> to place the files into the VCMI app. <strong>Finder does not display copy progress in old macOS versions</strong>, so wait about 10 minutes for the process to finish.</p>
</li>
</ol>
</details>

<details>
<summary>Step 2.b: Using the Files App</summary>
<br>

<p>If the data files are on your iOS device (e.g., in a shared folder), copy them directly using the <strong>Files</strong> app.</p>
<ol>
  <li>Place the <strong>Data</strong>, <strong>Maps</strong>, and <strong>Mp3</strong> folders into the VCMI application folder.</li>
  <li>The VCMI app folder will appear alongside other app folders in the <strong>Files</strong> app.</li>
</ol>
<p><strong>NB</strong>: if you're going to transfer the files via Google Drive, be aware that Google Drive iOS app changes extension of <code>.snd</code> files to <code>.au</code>! Therefore after downloading the files you must change <code>.au</code> extension back to <code>.snd</code> on the respective files.</p>
</details>

<details>
<summary>Step 2.c: Installing data files with Xcode on macOS</summary>
<br>

<p>You can also upload files with Xcode. You need to prepare "container" for that.</p>
<ol>
  <li>Connect your device to your Mac</li>
  <li>Start Xcode</li>
  <li>Open Devices and Simulators window: Cmd+Shift+2 or Menu - Window - Devices and Simulators</li>
  <li>Select your device</li>
  <li>Select VCMI</li>
  <li>In the bottom find "three dots" or "cogwheel" button (it should be next to + - buttons) - click it - select Download Container...</li>
  <li>Place the game directories inside the downloaded container -&gt; AppData -&gt; Documents</li>
  <li>Click the "three dots" / "cogwheel" button in Xcode again -&gt; Replace Container... -&gt; select the downloaded container</li>
  <li>Wait until Xcode finishes copying, progress is visible (although it might be "indefinite")</li>
</ol>
</details>
</dd></dl>

</details>

## Step 3: Configuration settings

e) After installing VCMI, open the launcher and go to **Settings** in the left sidebar. Adjust the following video settings for the best experience:

- Set **Reserved Screen Area** to **0%**.
- Increase **Interface Scaling** to the maximum value suitable for your device (e.g., 250% for an 11" iPad Air).
- Set **Upscaling filter** to **xBRZ x2** if not selected by default. This will enable the VCMI HD upscaling that is similar in effect to HOMM3 HD mod. Higher xBRZ selections may tank your iOS device perfomance without providing a tangible benefit.

These settings will eliminate black bars and enable a full-screen VCMI experience. Enjoy!

## Game controls

- Tap: left click
- Tap and hold (long press): right click
- Tap in the bottom area (status bar): activate chat/console in the game

You can start game directly (avoiding the launcher) by changing setting in iOS Settings app - VCMI.

## Reporting bugs

- Please report about gameplay problem on forums: [Help & Bugs](https://forum.vcmi.eu/c/international-board/help-bugs)
- Please report iOS-specific issues in [this forum thread](https://forum.vcmi.eu/t/ios-port/820) or (better) at [GitHub](https://github.com/vcmi/vcmi/issues) with **iOS** label
