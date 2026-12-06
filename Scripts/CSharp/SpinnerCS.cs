using Polyphase;

public class SpinnerCS : Script3D
{
    [Property] public Vector3 AngularVelocity = new Vector3(0, 90, 0);

    public override void Tick(float deltaTime)
    {
        AddRotation(AngularVelocity * deltaTime);
    }
}
